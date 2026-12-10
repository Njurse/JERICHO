/* jer_sound.c — see JERICHO/include/jer_sound.h.
 *
 * The whole reserve rule is computed from the engine's own channel flags, so
 * there is no per-module bookkeeping to keep in sync: a voice counts as "taken"
 * the moment anything locks it (the engine at boot, or a module through here),
 * and jer_sound_lock refuses to add one when that would leave fewer than
 * JER_SFX_RESERVE unlocked. GetFreeChannel() therefore always has a voice to
 * hand the engine's own collision/explosion sounds.
 *
 * Engine-side (not in JERICHO/src) because it needs the game's channel table,
 * exactly like jer_hud.c needs the display buffer.
 */

#include "driver2.h"
#include "sound.h"		/* channels[], CHAN_LOCKED, LockChannel/UnlockChannel */
#include "jericho.h"
#include "jer_sound.h"
#include "gamesnd.h"	/* LoadBankFromLump, SOUND_BANK_SFX, SBK_ID_MENU */

#include <stdlib.h>	/* malloc/free - the module bank file is read whole */
#include <string.h>	/* memcpy/strcmp */

int jer_sound_locked_count(void)
{
	int i, n = 0;

	for (i = 0; i < MAX_SFX_CHANNELS; i++)
	{
		if (channels[i].flags & CHAN_LOCKED)
			n++;
	}

	return n;
}

int jer_sound_lock(int channel)
{
	if (channel < 0 || channel >= MAX_SFX_CHANNELS)
		return 0;

	// already locked (by us or the engine): nothing to do, and it IS held
	if (channels[channel].flags & CHAN_LOCKED)
		return 1;

	// keep JER_SFX_RESERVE voices reachable for the engine's own SFX
	if (jer_sound_locked_count() >= MAX_SFX_CHANNELS - JER_SFX_RESERVE)
		return 0;

	LockChannel(channel);

	return 1;
}

void jer_sound_unlock(int channel)
{
	if (channel < 0 || channel >= MAX_SFX_CHANNELS)
		return;

	UnlockChannel(channel);
}

/* Drop every lock, the engine's own included: ResetSound clears them all at a level
 * change and main.c re-locks the three it reserves, so a blanket clear here is the
 * same state a fresh level starts from, and it is the only thing that can recover a
 * voice a module locked and never gave back. */
void jer_sound_release_all(void)
{
	int i, n = 0;

	for (i = 0; i < MAX_SFX_CHANNELS; i++)
	{
		if (channels[i].flags & CHAN_LOCKED)
			n++;

		UnlockChannel(i);
	}

	jer_log("[jer_sound] frontend entry: %d locked voice(s) released (%d/%d held after)\n",
		n, jer_sound_locked_count(), MAX_SFX_CHANNELS);
}

int jer_sound_ensure(int* channel)
{
	if (channel == NULL)
		return -1;

	if (*channel < 0)
	{
		int c = GetFreeChannel(1);

		if (c < 0 || !jer_sound_lock(c))
		{
			*channel = -1;
			return -1;		/* play unlocked */
		}

		*channel = c;
	}
	else if (!jer_sound_lock(*channel))
	{
		// our cached voice is no longer locked (ResetSound clears every lock at
		// a level change) and re-locking it would eat the reserve: drop it and
		// play unlocked rather than hold a voice we do not own
		*channel = -1;
		return -1;
	}

	return *channel;
}

int jer_sound_channel_busy(int channel)
{
	if (channel < 0 || channel >= MAX_SFX_CHANNELS)
		return 0;

	return (channels[channel].time != 0) ? 1 : 0;
}

/* ---- frontend samples in game (see jer_sound.h) ---------------------- */

static int gJerMenuBankWanted = 0;
static int gJerMenuBankBase = -1;
static int gJerMenuBankCount = 0;

void jer_sound_request_menu_bank(void)
{
	gJerMenuBankWanted = 1;
}

typedef struct JerSoundLumpReq
{
	int used;
	int bank;
	int lump;
	int maxSamples;
	int base;	/* first sample index after load, -1 if none */
	int count;
} JerSoundLumpReq;

static JerSoundLumpReq gJerLump[JER_SOUND_LUMP_MAX];

int jer_sound_request_lump(int bank, int lump, int maxSamples)
{
	int i, freeSlot = -1;

	if (bank < 0 || lump < 0)
		return -1;

	for (i = 0; i < JER_SOUND_LUMP_MAX; i++)
	{
		if (!gJerLump[i].used)
		{
			if (freeSlot < 0)
				freeSlot = i;
			continue;
		}

		if (gJerLump[i].bank == bank && gJerLump[i].lump == lump)
		{
			/* a tighter cap wins; -1 means "the whole lump" and is the
			 * looser bound, so it never overwrites a real cap */
			if (maxSamples >= 0 && (gJerLump[i].maxSamples < 0 ||
				maxSamples < gJerLump[i].maxSamples))
				gJerLump[i].maxSamples = maxSamples;
			return i;
		}
	}

	if (freeSlot < 0)
		return -1;

	gJerLump[freeSlot].used = 1;
	gJerLump[freeSlot].bank = bank;
	gJerLump[freeSlot].lump = lump;
	gJerLump[freeSlot].maxSamples = maxSamples;
	gJerLump[freeSlot].base = -1;
	gJerLump[freeSlot].count = 0;
	return freeSlot;
}

int jer_sound_lump_base(int slot)
{
	if (slot < 0 || slot >= JER_SOUND_LUMP_MAX || !gJerLump[slot].used)
		return -1;
	return gJerLump[slot].base;
}

int jer_sound_lump_count(int slot)
{
	if (slot < 0 || slot >= JER_SOUND_LUMP_MAX || !gJerLump[slot].used)
		return 0;
	return gJerLump[slot].count;
}

static void JerLoadRequestedModBanks(void);

void jer_sound_load_requested_banks(void)
{
	int before;
	int i;

	gJerMenuBankBase = -1;
	gJerMenuBankCount = 0;

	if (gJerMenuBankWanted)
	{
		/* Only the four JER_MENU_SFX_* samples are needed. Loading the whole
		 * frontend lump overflowed the in-game SFX bank, which refused it
		 * outright, so every jer_sound_menu_play was silently a no-op. */
		before = GetSoundBankSampleCount(SOUND_BANK_SFX);
		gJerMenuBankCount = LoadBankFromLumpMax(SOUND_BANK_SFX, SBK_ID_MENU, JER_MENU_SFX_COUNT);

		if (gJerMenuBankCount > 0)
			gJerMenuBankBase = before;
		else
			gJerMenuBankCount = 0;

		jer_log("[jer_sound] menu samples in game: %d at SFX %d (bank held %d of %d)\n",
			gJerMenuBankCount, gJerMenuBankBase, before, GetSoundBankCapacity());
	}

	for (i = 0; i < JER_SOUND_LUMP_MAX; i++)
	{
		gJerLump[i].base = -1;
		gJerLump[i].count = 0;

		if (!gJerLump[i].used)
			continue;

		before = GetSoundBankSampleCount(gJerLump[i].bank);
		gJerLump[i].count = LoadBankFromLumpMax(gJerLump[i].bank, gJerLump[i].lump,
			gJerLump[i].maxSamples);

		if (gJerLump[i].count > 0)
			gJerLump[i].base = before;
		else
			gJerLump[i].count = 0;

		jer_log("[jer_sound] lump %d -> bank %d: %d sample(s) at %d (bank held %d of %d)\n",
			gJerLump[i].lump, gJerLump[i].bank, gJerLump[i].count, gJerLump[i].base,
			before, GetSoundBankCapacity());
	}

	JerLoadRequestedModBanks();
}

int jer_sound_menu_play(int sample)
{
	if (gJerMenuBankBase < 0 || sample < 0 || sample >= gJerMenuBankCount)
		return -1;

	return FESound(gJerMenuBankBase + sample);
}

/* ---- module sound banks (see jer_sound.h) ---------------------------- *
 * A module can ship a PSX dynamic bank beside its WAVs and have the engine
 * append it to a SOUND_BANK_* destination at every level load. The file is the
 * format LoadSoundBankDynamic() already reads:
 *
 *     int32 count, count x 16-byte (address, length, loop, rate), VAG payload
 *
 * The request is loaded in jer_sound_load_requested_banks(), i.e. BEFORE the
 * car-import memtop, so an imported car can never rewind over it. The sample
 * indices are only meaningful after that load: ask base/count then.
 */
#ifndef PSX

#define JER_BANK_ID_MAX 32

typedef struct JerSoundBankReq
{
	int used;
	char modId[JER_BANK_ID_MAX];
	char name[JER_BANK_ID_MAX];
	int bank;
	int base;	/* first sample index after load, -1 if none */
	int count;
} JerSoundBankReq;

static JerSoundBankReq gJerBank[JER_SOUND_BANK_MAX];

static int JerSoundFileExists(const char* path)
{
	FILE* f = fopen(path, "rb");

	if (f == NULL)
		return 0;

	fclose(f);
	return 1;
}

/* <root>/MODS/<modId>/sounds/<name><ext>: the repo tree first (a dev build),
 * then the shipped mirror beside the exe. Returns 1 and fills `out` when a file
 * is there. */
static int JerModAssetPath(const char* modId, const char* name, const char* ext,
			   char* out, int cap)
{
	const char* root = jer_root_dir();
	char rel[192];

	if (root == NULL || modId == NULL || name == NULL || ext == NULL ||
	    out == NULL || cap <= 0)
		return 0;

	snprintf(rel, sizeof(rel), "MODS/%s/sounds/%s%s", modId, name, ext);
	snprintf(out, (size_t)cap, "%s/../../../../JERICHO/%s", root, rel);

	if (JerSoundFileExists(out))
		return 1;

	snprintf(out, (size_t)cap, "%s/%s", root, rel);
	return JerSoundFileExists(out);
}

int jer_sound_request_mod_bank(const char* modId, const char* name, int bank)
{
	int i, freeSlot = -1;

	if (modId == NULL || name == NULL || modId[0] == 0 || name[0] == 0)
		return -1;

	if (bank < 0 || bank > SOUND_BANK_TANNER)
		return -1;

	for (i = 0; i < JER_SOUND_BANK_MAX; i++)
	{
		if (!gJerBank[i].used)
		{
			if (freeSlot < 0)
				freeSlot = i;
			continue;
		}

		if (gJerBank[i].bank == bank &&
		    strcmp(gJerBank[i].modId, modId) == 0 &&
		    strcmp(gJerBank[i].name, name) == 0)
			return i;
	}

	if (freeSlot < 0)
		return -1;

	gJerBank[freeSlot].used = 1;
	snprintf(gJerBank[freeSlot].modId, sizeof(gJerBank[freeSlot].modId),
		"%s", modId);
	snprintf(gJerBank[freeSlot].name, sizeof(gJerBank[freeSlot].name),
		"%s", name);
	gJerBank[freeSlot].bank = bank;
	gJerBank[freeSlot].base = -1;
	gJerBank[freeSlot].count = 0;
	return freeSlot;
}

int jer_sound_mod_bank_base(int slot)
{
	if (slot < 0 || slot >= JER_SOUND_BANK_MAX || !gJerBank[slot].used)
		return -1;

	return gJerBank[slot].base;
}

int jer_sound_mod_bank_count(int slot)
{
	if (slot < 0 || slot >= JER_SOUND_BANK_MAX || !gJerBank[slot].used)
		return 0;

	return gJerBank[slot].count;
}

/* Read one module bank file and append it to its destination. Runs at level
 * load, BEFORE the car-import memtop; a failure leaves base/count at -1/0 so
 * every caller keeps its stock sample. The file is the same layout
 * LoadSoundBankDynamic reads: int32 count, count x 16-byte entries, payload. */
static void JerLoadRequestedModBanks(void)
{
	int i;

	for (i = 0; i < JER_SOUND_BANK_MAX; i++)
	{
		char path[400];
		FILE* f;
		long size;
		unsigned char* buf;
		int count, payloadSize;
		long header;
		int before, got;
		int e, valid = 1;

		gJerBank[i].base = -1;
		gJerBank[i].count = 0;

		if (!gJerBank[i].used)
			continue;

		if (!JerModAssetPath(gJerBank[i].modId, gJerBank[i].name, ".sbk",
				     path, sizeof(path)))
		{
			jer_log("[jer_sound] mod bank %s/%s: missing\n",
				gJerBank[i].modId, gJerBank[i].name);
			continue;
		}

		f = fopen(path, "rb");

		if (f == NULL)
		{
			jer_log("[jer_sound] mod bank %s: unreadable\n", path);
			continue;
		}

		if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 ||
		    fseek(f, 0, SEEK_SET) != 0)
		{
			fclose(f);
			jer_log("[jer_sound] mod bank %s: cannot size\n", path);
			continue;
		}

		if (size < (long)(sizeof(int) + 16) || size > 2L * 1024L * 1024L)
		{
			fclose(f);
			jer_log("[jer_sound] mod bank %s: bad size %ld\n", path, size);
			continue;
		}

		buf = (unsigned char*)malloc((size_t)size);

		if (buf == NULL || fread(buf, 1, (size_t)size, f) != (size_t)size)
		{
			fclose(f);
			free(buf);
			jer_log("[jer_sound] mod bank %s: read failed\n", path);
			continue;
		}

		fclose(f);

		memcpy(&count, buf, sizeof(count));

		if (count <= 0 || count > GetSoundBankCapacity())
		{
			free(buf);
			jer_log("[jer_sound] mod bank %s: bad sample count %d\n",
				path, count);
			continue;
		}

		header = (long)sizeof(int) + (long)count * 16L;

		if (header > size)
		{
			free(buf);
			jer_log("[jer_sound] mod bank %s: truncated header\n", path);
			continue;
		}

		payloadSize = (int)size - (int)header;

		for (e = 0; e < count; e++)
		{
			unsigned int addr, length, loop, rate;

			memcpy(&addr, buf + sizeof(int) + e * 16 + 0, 4);
			memcpy(&length, buf + sizeof(int) + e * 16 + 4, 4);
			memcpy(&loop, buf + sizeof(int) + e * 16 + 8, 4);
			memcpy(&rate, buf + sizeof(int) + e * 16 + 12, 4);

			if (length == 0 || (length % 16) != 0 ||
			    addr > (unsigned)payloadSize ||
			    length > (unsigned)payloadSize - addr ||
			    loop > 1 || rate < 4000 || rate > 44100)
			{
				valid = 0;
				break;
			}
		}

		if (!valid)
		{
			free(buf);
			jer_log("[jer_sound] mod bank %s: invalid entry (payload %d)\n",
				path, payloadSize);
			continue;
		}

		if (!SoundBankHasRoom(gJerBank[i].bank, count))
		{
			free(buf);
			jer_log("[jer_sound] mod bank %s: bank %d has %d of %d samples, needs %d\n",
				path, gJerBank[i].bank,
				GetSoundBankSampleCount(gJerBank[i].bank),
				GetSoundBankCapacity(), count);
			continue;
		}

		if (payloadSize > SoundBankSpuRoom())
		{
			free(buf);
			jer_log("[jer_sound] mod bank %s: %d bytes of VAG, %d free\n",
				path, payloadSize, SoundBankSpuRoom());
			continue;
		}

		before = GetSoundBankSampleCount(gJerBank[i].bank);
		got = LoadSoundBankDynamic((char*)buf, (int)size, gJerBank[i].bank);

		if (got > 0)
		{
			gJerBank[i].base = before;
			gJerBank[i].count = got;
			jer_log("[jer_sound] mod bank %s -> bank %d: %d sample(s) at %d (bank held %d of %d)\n",
				path, gJerBank[i].bank, got, before,
				GetSoundBankSampleCount(gJerBank[i].bank),
				GetSoundBankCapacity());
		}
		else
		{
			jer_log("[jer_sound] mod bank %s: LoadSoundBankDynamic refused it\n",
				path);
		}

		free(buf);
	}
}

#else /* PSX */

static void JerLoadRequestedModBanks(void)
{
}

int jer_sound_request_mod_bank(const char* modId, const char* name, int bank)
{
	(void)modId;
	(void)name;
	(void)bank;
	return -1;
}

int jer_sound_mod_bank_base(int slot)
{
	(void)slot;
	return -1;
}

int jer_sound_mod_bank_count(int slot)
{
	(void)slot;
	return 0;
}

#endif /* PSX */

/* ------------------------------------------------------------------ */
/* Loose mod WAVs, resampled to Driver 2 PSX SPU quality + disk cache  */
/* ------------------------------------------------------------------ */

#ifndef PSX
#include "../utils/audio_source/snd_wav_cache.h"
#include "AL/al.h"
#include <math.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

#define JER_WAVX_CACHE	128
#define JER_WAVX_VOICES	8
#define JER_WAV_CACHE_TAG "d2v1"

typedef struct JerWavXEntry
{
	char key[128];			/* "<modId>/<rel>@<rate>" */
	int missing;
	ALuint buffer;
} JerWavXEntry;

static JerWavXEntry gJerWavX[JER_WAVX_CACHE];
static int gJerWavXCount = 0;
static ALuint gJerWavXVoice[JER_WAVX_VOICES];
static int gJerWavXVoicesUp = 0;
static int gJerWavXNext = 0;

/* <root>/MODS/<modId>/<rel>.wav, repo copy first (as JerModAssetPath) */
static int JerModRelPath(const char* modId, const char* rel, char* out, int cap)
{
	const char* root = jer_root_dir();
	char tail[220];

	if (root == NULL || modId == NULL || rel == NULL || out == NULL || cap <= 0)
		return 0;

	snprintf(tail, sizeof(tail), "MODS/%s/%s.wav", modId, rel);
	snprintf(out, (size_t)cap, "%s/../../../../JERICHO/%s", root, tail);

	if (JerSoundFileExists(out))
		return 1;

	snprintf(out, (size_t)cap, "%s/%s", root, tail);
	return JerSoundFileExists(out);
}

static void JerWavMkdirParents(const char* filePath)
{
	char tmp[512];
	char* p;

	if (filePath == NULL)
		return;

	snprintf(tmp, sizeof(tmp), "%s", filePath);

	for (p = tmp + 1; *p != '\0'; p++)
	{
		if (*p == '/' || *p == '\\')
		{
			char saved = *p;
			/* skip Windows drive root like "C:/" */
			if (p > tmp && p[-1] == ':')
				continue;
			*p = '\0';
#ifdef _WIN32
			_mkdir(tmp);
#else
			mkdir(tmp, 0755);
#endif
			*p = saved;
		}
	}
}

/* Build <root>/CACHE/wav/<modId>/<rel>_<rate>_d2v1.wav, rejecting traversal. */
static int JerWavCachePath(const char* modId, const char* rel, int targetRate,
			   char* out, int cap)
{
	const char* root = jer_root_dir();

	if (root == NULL || modId == NULL || rel == NULL || out == NULL || cap <= 0)
		return 0;

	if (strstr(modId, "..") != NULL || strstr(rel, "..") != NULL ||
	    strchr(modId, ':') != NULL || strchr(rel, ':') != NULL)
		return 0;

	snprintf(out, (size_t)cap, "%s/CACHE/wav/%s/%s_%d_%s.wav",
		root, modId, rel, targetRate, JER_WAV_CACHE_TAG);
	return 1;
}

/* Check whether cachePath exists and is at least as fresh as srcPath. */
static int JerWavCacheIsFresh(const char* srcPath, const char* cachePath)
{
#ifdef _WIN32
	struct _stat stSrc, stCache;
	if (_stat(srcPath, &stSrc) != 0 || _stat(cachePath, &stCache) != 0)
		return 0;
#else
	struct stat stSrc, stCache;
	if (stat(srcPath, &stSrc) != 0 || stat(cachePath, &stCache) != 0)
		return 0;
#endif
	if (stCache.st_size <= 44)
		return 0;

	return stCache.st_mtime >= stSrc.st_mtime;
}

static void JerPutU16LE(u_char* p, unsigned int v)
{
	p[0] = (u_char)(v & 0xffu);
	p[1] = (u_char)((v >> 8) & 0xffu);
}

static void JerPutU32LE(u_char* p, unsigned int v)
{
	p[0] = (u_char)(v & 0xffu);
	p[1] = (u_char)((v >> 8) & 0xffu);
	p[2] = (u_char)((v >> 16) & 0xffu);
	p[3] = (u_char)((v >> 24) & 0xffu);
}

static unsigned int JerGetU16LE(const u_char* p)
{
	return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

static unsigned int JerGetU32LE(const u_char* p)
{
	return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
	       ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static int JerWavWriteCachedPcm(const char* cachePath, const short* pcm, int count, int hz)
{
	u_char hdr[44];
	unsigned int dataBytes;
	FILE* f;

	if (cachePath == NULL || pcm == NULL || count <= 0 || hz <= 0)
		return 0;

	JerWavMkdirParents(cachePath);

	f = fopen(cachePath, "wb");
	if (f == NULL)
		return 0;

	dataBytes = (unsigned int)count * 2u;
	memcpy(hdr + 0, "RIFF", 4);
	JerPutU32LE(hdr + 4, 36u + dataBytes);
	memcpy(hdr + 8, "WAVE", 4);
	memcpy(hdr + 12, "fmt ", 4);
	JerPutU32LE(hdr + 16, 16u);
	JerPutU16LE(hdr + 20, 1u);			/* PCM */
	JerPutU16LE(hdr + 22, 1u);			/* mono */
	JerPutU32LE(hdr + 24, (unsigned int)hz);
	JerPutU32LE(hdr + 28, (unsigned int)hz * 2u);	/* byte rate */
	JerPutU16LE(hdr + 32, 2u);			/* block align */
	JerPutU16LE(hdr + 34, 16u);			/* bits per sample */
	memcpy(hdr + 36, "data", 4);
	JerPutU32LE(hdr + 40, dataBytes);

	if (fwrite(hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
	    fwrite(pcm, sizeof(short), (size_t)count, f) != (size_t)count)
	{
		fclose(f);
		return 0;
	}

	fclose(f);
	return 1;
}

static short* JerWavReadCachedPcm(const char* cachePath, int* outCount, int* outRate)
{
	u_char hdr[44];
	unsigned int fmt, ch, hz, bits, dataBytes;
	int count;
	short* pcm;
	FILE* f;

	if (cachePath == NULL || outCount == NULL || outRate == NULL)
		return NULL;

	f = fopen(cachePath, "rb");
	if (f == NULL)
		return NULL;

	if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr))
	{
		fclose(f);
		return NULL;
	}

	if (memcmp(hdr + 0, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0 ||
	    memcmp(hdr + 12, "fmt ", 4) != 0 || memcmp(hdr + 36, "data", 4) != 0)
	{
		fclose(f);
		return NULL;
	}

	fmt = JerGetU16LE(hdr + 20);
	ch = JerGetU16LE(hdr + 22);
	hz = JerGetU32LE(hdr + 24);
	bits = JerGetU16LE(hdr + 34);
	dataBytes = JerGetU32LE(hdr + 40);

	if (fmt != 1u || ch != 1u || bits != 16u || hz == 0u || dataBytes < 2u || (dataBytes & 1u) != 0u)
	{
		fclose(f);
		return NULL;
	}

	count = (int)(dataBytes / 2u);
	pcm = (short*)malloc(sizeof(short) * (size_t)count);
	if (pcm == NULL)
	{
		fclose(f);
		return NULL;
	}

	if (fread(pcm, sizeof(short), (size_t)count, f) != (size_t)count)
	{
		free(pcm);
		fclose(f);
		return NULL;
	}

	fclose(f);
	*outCount = count;
	*outRate = (int)hz;
	return pcm;
}

/* Authentic PSX SPU 4-bit VAG ADPCM encode->decode roundtrip (28-sample blocks,
 * 5 predictor filters, 4-bit signed nibbles, ~4.57 bits/sample) so imported WAVs
 * match Driver 2's native PSX SFX bitrate and warmth. */
static void JerWavVagRoundtrip(short* pcm, int count)
{
	static const double kF0[5] = { 0.0, 60.0 / 64.0, 115.0 / 64.0, 98.0 / 64.0, 122.0 / 64.0 };
	static const double kF1[5] = { 0.0, 0.0,         -52.0 / 64.0, -55.0 / 64.0, -60.0 / 64.0 };
	double s1 = 0.0, s2 = 0.0;
	int off;

	for (off = 0; off < count; off += 28)
	{
		int n = count - off;
		int f, i;
		int bestF = 0;
		double bestErr = 1e30;
		short bestOut[28];
		double bestS1 = s1, bestS2 = s2;

		if (n > 28)
			n = 28;

		for (f = 0; f < 5; f++)
		{
			double ps1 = s1, ps2 = s2;
			double maxAbs = 0.0;
			int sh = 12;
			double step, ds1 = s1, ds2 = s2, err2 = 0.0;
			short cand[28];

			/* open-loop residual peak to choose the 4-bit shift factor (0..12) */
			for (i = 0; i < n; i++)
			{
				double target = (double)pcm[off + i];
				double d = fabs(target - (kF0[f] * ps1 + kF1[f] * ps2));
				if (d > maxAbs)
					maxAbs = d;
				ps2 = ps1;
				ps1 = target;
			}

			while (sh > 0)
			{
				double maxRange = 7.5 * (double)(4096 >> sh);
				if (maxAbs <= maxRange)
					break;
				sh--;
			}

			step = (double)(4096 >> sh);

			/* closed-loop quantize + decode using the SPU predictor */
			for (i = 0; i < n; i++)
			{
				double target = (double)pcm[off + i];
				double pred = kF0[f] * ds1 + kF1[f] * ds2;
				double resid = target - pred;
				int nib = (int)floor(resid / step + 0.5);
				double dec, e;

				if (nib > 7) nib = 7;
				if (nib < -8) nib = -8;

				dec = pred + (double)nib * step;
				if (dec > 32767.0) dec = 32767.0;
				if (dec < -32768.0) dec = -32768.0;

				e = target - dec;
				err2 += e * e;

				cand[i] = (short)dec;
				ds2 = ds1;
				ds1 = dec;
			}

			if (err2 < bestErr)
			{
				bestErr = err2;
				bestF = f;
				bestS1 = ds1;
				bestS2 = ds2;
				memcpy(bestOut, cand, sizeof(short) * (size_t)n);
			}
		}

		(void)bestF;
		memcpy(pcm + off, bestOut, sizeof(short) * (size_t)n);
		s1 = bestS1;
		s2 = bestS2;
	}
}

/* decode to mono float, anti-aliased downsample to targetRate (never up), 16-bit + VAG */
static short* JerWavResample(const u_char* data, int bytes, int channels, int bits,
			     int rate, int targetRate, int* outCount, int* outRate)
{
	int frameBytes = channels * (bits / 8);
	int frames, nOut, i;
	int wantHz = (targetRate > 0) ? targetRate : JER_D2_SFX_RATE;
	int outHz = (rate > wantHz) ? wantHz : rate;
	float* mono;
	short* out;

	if (frameBytes <= 0 || (bits != 8 && bits != 16) || channels < 1 || channels > 2 || rate <= 0)
		return NULL;

	frames = bytes / frameBytes;

	if (frames <= 0)
		return NULL;

	mono = (float*)malloc(sizeof(float) * (size_t)frames);

	if (mono == NULL)
		return NULL;

	for (i = 0; i < frames; i++)
	{
		float acc = 0.0f;
		int c;

		for (c = 0; c < channels; c++)
		{
			if (bits == 16)
				acc += (float)((const short*)data)[i * channels + c] / 32768.0f;
			else
				acc += ((float)data[i * channels + c] - 128.0f) / 128.0f;
		}

		mono[i] = acc / (float)channels;
	}

	/* Gentle 1-pole pre-lowpass before decimation so highs roll off cleanly
	 * instead of aliasing when downsampling from 44.1/48 kHz to 11025 Hz. */
	if (rate > outHz)
	{
		float cutoff = (float)outHz * 0.42f;
		float rc = 1.0f / (6.2831853f * cutoff);
		float dt = 1.0f / (float)rate;
		float alpha = dt / (rc + dt);
		float y = mono[0];

		for (i = 1; i < frames; i++)
		{
			y += alpha * (mono[i] - y);
			mono[i] = y;
		}
	}

	nOut = (int)((long long)frames * outHz / rate);

	if (nOut < 1)
		nOut = 1;

	out = (short*)malloc(sizeof(short) * (size_t)nOut);

	if (out == NULL)
	{
		free(mono);
		return NULL;
	}

	for (i = 0; i < nOut; i++)
	{
		double a = (double)i * rate / outHz;
		double b = (double)(i + 1) * rate / outHz;
		int ia = (int)a;
		int ib = (int)b;
		double sum = 0.0, w = 0.0;
		int k;

		if (ib >= frames) ib = frames - 1;
		if (ia > ib) ia = ib;

		for (k = ia; k <= ib; k++)
		{
			sum += mono[k];
			w += 1.0;
		}

		{
			double v = (w > 0.0 ? sum / w : 0.0) * 32767.0;

			if (v > 32767.0) v = 32767.0;
			if (v < -32768.0) v = -32768.0;
			out[i] = (short)v;
		}
	}

	free(mono);

	/* Match Driver 2's PSX SPU 4-bit VAG ADPCM quality */
	JerWavVagRoundtrip(out, nOut);

	*outCount = nOut;
	*outRate = outHz;
	return out;
}

static JerWavXEntry* JerWavXFind(const char* modId, const char* rel, int targetRate)
{
	char key[128], path[400], cachePath[512];
	int effRate = (targetRate > 0) ? targetRate : JER_D2_SFX_RATE;
	int haveCachePath;
	JerWavXEntry* e;
	int i;
	CSoundSource_WaveCache* wav;

	snprintf(key, sizeof(key), "%s/%s@%d", modId, rel, effRate);

	for (i = 0; i < gJerWavXCount; i++)
	{
		if (strcmp(gJerWavX[i].key, key) == 0)
			return &gJerWavX[i];
	}

	if (gJerWavXCount >= JER_WAVX_CACHE)
		return NULL;

	e = &gJerWavX[gJerWavXCount++];
	memset(e, 0, sizeof(*e));
	snprintf(e->key, sizeof(e->key), "%s", key);
	e->missing = 1;

	if (!JerModRelPath(modId, rel, path, sizeof(path)))
	{
		jer_log("[jer_sound] mod wav %s/%s: missing\n", modId, rel);
		return e;
	}

	haveCachePath = JerWavCachePath(modId, rel, effRate, cachePath, sizeof(cachePath));

	/* Fast path: reuse cached Driver 2-quality WAV on disk if fresher than source */
	if (haveCachePath && JerWavCacheIsFresh(path, cachePath))
	{
		int count = 0, hz = 0;
		short* pcm = JerWavReadCachedPcm(cachePath, &count, &hz);

		if (pcm != NULL)
		{
			alGenBuffers(1, &e->buffer);
			alBufferData(e->buffer, AL_FORMAT_MONO16, pcm, count * (int)sizeof(short), hz);
			free(pcm);
			e->missing = 0;
			jer_log("[jer_sound] mod wav %s/%s: cache hit (%d Hz D2 VAG)\n", modId, rel, hz);
			return e;
		}
	}

	wav = new CSoundSource_WaveCache();

	if (wav->Load(path))
	{
		int bytes = 0, count = 0, hz = 0;
		const u_char* data = wav->GetDataPtr(bytes);
		soundFormat_t* fmt = wav->GetFormat();
		short* pcm = JerWavResample(data, bytes, fmt->channels, fmt->bitwidth,
					    fmt->frequency, effRate, &count, &hz);

		if (pcm != NULL)
		{
			int cached = 0;

			alGenBuffers(1, &e->buffer);
			alBufferData(e->buffer, AL_FORMAT_MONO16, pcm, count * (int)sizeof(short), hz);

			if (haveCachePath)
				cached = JerWavWriteCachedPcm(cachePath, pcm, count, hz);

			free(pcm);
			e->missing = 0;
			jer_log("[jer_sound] mod wav %s: %d Hz %d-bit x%d -> %d Hz D2 VAG mono%s\n",
				path, fmt->frequency, fmt->bitwidth, fmt->channels, hz,
				cached ? " (cached)" : "");
		}
		else
			jer_log("[jer_sound] mod wav %s: unsupported format\n", path);
	}
	else
		jer_log("[jer_sound] mod wav %s: unreadable\n", path);

	wav->Unload();
	delete wav;
	return e;
}

int jer_sound_mod_wav_play(const char* modId, const char* name)
{
	char rel[200];

	if (modId == NULL || name == NULL)
		return 0;

	snprintf(rel, sizeof(rel), "sounds/%s", name);
	return jer_sound_mod_wav_play_ex(modId, rel, JER_D2_SFX_RATE, 100, 100);
}

int jer_sound_mod_wav_play_ex(const char* modId, const char* rel, int targetRate,
			      int gainPct, int pitchPct)
{
	JerWavXEntry* e;
	ALuint src;

	if (modId == NULL || rel == NULL)
		return 0;

	e = JerWavXFind(modId, rel, targetRate);

	if (e == NULL || e->missing)
		return 0;

	if (!gJerWavXVoicesUp)
	{
		int i;

		alGenSources(JER_WAVX_VOICES, gJerWavXVoice);

		for (i = 0; i < JER_WAVX_VOICES; i++)
		{
			alSourcei(gJerWavXVoice[i], AL_LOOPING, 0);
			alSourcei(gJerWavXVoice[i], AL_SOURCE_RELATIVE, AL_TRUE);
		}

		gJerWavXVoicesUp = 1;
	}

	src = gJerWavXVoice[gJerWavXNext];
	gJerWavXNext = (gJerWavXNext + 1) % JER_WAVX_VOICES;

	alSourceStop(src);
	alSourcei(src, AL_BUFFER, (ALint)e->buffer);
	alSourcef(src, AL_GAIN, (float)((10000 + gMasterVolume) / 79) / 128.0f * (float)gainPct / 100.0f);
	alSourcef(src, AL_PITCH, (float)pitchPct / 100.0f);
	alSourcePlay(src);

	return 1;
}

#define JER_WAVX_LOOPS	4
static ALuint gJerWavXLoop[JER_WAVX_LOOPS];
static int gJerWavXLoopUp = 0;
static int gJerWavXLoopBusy[JER_WAVX_LOOPS];

int jer_sound_mod_wav_loop_start(const char* modId, const char* rel, int targetRate, int gainPct)
{
	JerWavXEntry* e;
	int i;

	if (modId == NULL || rel == NULL)
		return 0;

	e = JerWavXFind(modId, rel, targetRate);

	if (e == NULL || e->missing)
		return 0;

	if (!gJerWavXLoopUp)
	{
		alGenSources(JER_WAVX_LOOPS, gJerWavXLoop);

		for (i = 0; i < JER_WAVX_LOOPS; i++)
		{
			alSourcei(gJerWavXLoop[i], AL_LOOPING, 1);
			alSourcei(gJerWavXLoop[i], AL_SOURCE_RELATIVE, AL_TRUE);
		}

		gJerWavXLoopUp = 1;
	}

	for (i = 0; i < JER_WAVX_LOOPS; i++)
	{
		if (gJerWavXLoopBusy[i])
			continue;

		gJerWavXLoopBusy[i] = 1;
		alSourceStop(gJerWavXLoop[i]);
		alSourcei(gJerWavXLoop[i], AL_BUFFER, (ALint)e->buffer);
		alSourcef(gJerWavXLoop[i], AL_GAIN, (float)((10000 + gMasterVolume) / 79) / 128.0f * (float)gainPct / 100.0f);
		alSourcePlay(gJerWavXLoop[i]);
		return i + 1;
	}

	return 0;
}

void jer_sound_mod_wav_loop_stop(int handle)
{
	if (!gJerWavXLoopUp || handle < 1 || handle > JER_WAVX_LOOPS || !gJerWavXLoopBusy[handle - 1])
		return;

	alSourceStop(gJerWavXLoop[handle - 1]);
	gJerWavXLoopBusy[handle - 1] = 0;
}

void jer_sound_mod_wav_loop_stop_all(void)
{
	int i;

	for (i = 1; i <= JER_WAVX_LOOPS; i++)
		jer_sound_mod_wav_loop_stop(i);
}
#else
int jer_sound_mod_wav_loop_start(const char* modId, const char* rel, int targetRate, int gainPct)
{
	(void)modId; (void)rel; (void)targetRate; (void)gainPct;
	return 0;
}

void jer_sound_mod_wav_loop_stop(int handle) { (void)handle; }
void jer_sound_mod_wav_loop_stop_all(void) {}

int jer_sound_mod_wav_play_ex(const char* modId, const char* rel, int targetRate, int gainPct, int pitchPct)
{
	(void)modId; (void)rel; (void)targetRate; (void)gainPct; (void)pitchPct;
	return 0;
}

int jer_sound_mod_wav_play(const char* modId, const char* name)
{
	(void)modId;
	(void)name;
	return 0;
}
#endif
