/*
 * Files opened from their own folder. The game opens some 20,000 files by full
 * path, and FAT walks each path from the top: the root, the game's folder, ROM
 * with its 360 folders, then the file's. Each step reads the card. Folders do
 * not move while the game runs, so where one starts is kept, and a file is
 * looked for there alone.
 *
 * FatFs keeps the current folder of a volume in one word, which a path with no
 * leading slash starts from. Its place is libogc 3.1's and is checked on the
 * volume before use. Every other path here is a full one, so the word is this
 * file's alone; one lock covers it and the call that reads it.
 *
 * FFXI_WII_FOLDERS=0: off. Included by plat_posix.c.
 */
#pragma once
#include <ogc/mutex.h>
#include <stdint.h>
#include <string.h>
#include <sys/iosupport.h>

enum {
	FOLDERS = 512,
	FOLDER_VOLUMES = 2, /* sd: and usb: */
	FOLDER_CDIR = 40, /* FatFs' cdir in libfat's device data */
};

struct FatVolume {
	char name[8]; /* "usb:" */
	uint32_t *cdir;
	int checked;
};

static struct {
	int on;
	mutex_t lock;
	struct FatVolume vol[FOLDER_VOLUMES];
	struct {
		uint64_t key;
		uint32_t cluster;
	} at[FOLDERS];
	uint32_t hits, walks, missed;
} g_folders = { .on = -1 };

static uint64_t folder_key(const char *p, size_t n)
{
	uint64_t h = 1469598103934665603ull;

	for (size_t i = 0; i < n; ++i) {
		const unsigned char c = (unsigned char)p[i];

		h = (h ^ (c >= 'a' && c <= 'z' ? c - 32u : c)) *
		    1099511628211ull;
	}
	return h ? h : 1;
}

static int folder_chdir(const devoptab_t *d, const char *path)
{
	struct _reent r;

	memset(&r, 0, sizeof(r));
	r.deviceData = d->deviceData;
	return d->chdir_r(&r, path);
}

/*
 * The word moves with the folder: the root's value, another in `dir`, the
 * root's again.
 */
static void folder_check(struct FatVolume *v, const devoptab_t *d,
			 const char *dir)
{
	uint32_t *w = (uint32_t *)((uint8_t *)d->deviceData + FOLDER_CDIR);
	char root[12];
	uint32_t a, b;

	v->checked = 1;
	snprintf(root, sizeof(root), "%s/", v->name);
	if (folder_chdir(d, root))
		return;
	a = *w;
	if (folder_chdir(d, dir))
		return;
	b = *w;
	if (folder_chdir(d, root) || *w != a || a == b || b < 2)
		return;
	v->cdir = w;
}

static struct FatVolume *folder_volume(const char *path, const char *dir)
{
	const char *colon = strchr(path, ':');
	const size_t n = colon ? (size_t)(colon - path) + 1 : 0;
	const devoptab_t *d;
	struct FatVolume *v = NULL;

	if (!n || n >= sizeof(v->name) || colon[1] != '/')
		return NULL;
	for (int i = 0; i < FOLDER_VOLUMES && !v; ++i)
		if (!g_folders.vol[i].name[0] ||
		    (!strncmp(g_folders.vol[i].name, path, n) &&
		     !g_folders.vol[i].name[n]))
			v = &g_folders.vol[i];
	if (!v)
		return NULL;
	if (!v->checked) {
		memcpy(v->name, path, n);
		d = GetDeviceOpTab(path);
		if (d && d->deviceData && d->chdir_r)
			folder_check(v, d, dir);
		else
			v->checked = 1;
	}
	return v->cdir ? v : NULL;
}

/* the lock held: the volume turned to the path's folder, or NULL */
static struct FatVolume *folder_turn(const char *path, char *rel, size_t room,
				     int *fresh)
{
	const char *slash = strrchr(path, '/');
	char dir[512];
	const size_t n = slash ? (size_t)(slash - path) : 0;
	struct FatVolume *v;
	uint64_t key;
	uint32_t i;

	*fresh = 0;
	if (n < 6 || n >= sizeof(dir) || !slash[1])
		return NULL;
	memcpy(dir, path, n);
	dir[n] = 0;
	v = folder_volume(path, dir);
	if (!v || snprintf(rel, room, "%s%s", v->name, slash + 1) >= (int)room)
		return NULL;
	key = folder_key(dir, n);
	i = (uint32_t)(key ^ key >> 32) % FOLDERS;
	if (g_folders.at[i].key != key) {
		if (folder_chdir(GetDeviceOpTab(path), dir))
			return NULL;
		g_folders.at[i].key = key;
		g_folders.at[i].cluster = *v->cdir;
		g_folders.walks++;
		*fresh = 1;
	}
	*v->cdir = g_folders.at[i].cluster;
	return v;
}

static int folders_on(void)
{
	if (g_folders.on < 0) {
		const char *e = getenv("FFXI_WII_FOLDERS");

		g_folders.on = (!e || *e != '0') &&
			       !LWP_MutexInit(&g_folders.lock, false);
	}
	return g_folders.on;
}

static void folder_log(void)
{
	const uint32_t n = g_folders.hits + g_folders.missed;

	if (n == 1 || !(n % 250))
		rt_log("[folders] %u files opened from their own folder, %u folders found, %u not there; %s\n",
		       g_folders.hits, g_folders.walks, g_folders.missed,
		       g_folders.vol[0].cdir ? "the check passed" :
					       "the check failed: off");
}

/*
 * open(path, how) for a file that exists. A file not there is asked for by its
 * full path too: the folder may have been made again.
 */
static int folder_open(const char *path, int how)
{
	char rel[300];
	int fd = -1, fresh;

	if (!folders_on() || (how & (O_CREAT | O_TRUNC)))
		return open(path, how);
	LWP_MutexLock(g_folders.lock);
	if (folder_turn(path, rel, sizeof(rel), &fresh)) {
		fd = open(rel, how);
		g_folders.hits += fd >= 0;
		g_folders.missed += fd < 0;
		folder_log();
	}
	LWP_MutexUnlock(g_folders.lock);
	return fd >= 0 ? fd : open(path, how);
}

static int folder_stat(const char *path, struct stat *st)
{
	char rel[300];
	int r = -1, fresh;

	if (!folders_on())
		return stat(path, st);
	LWP_MutexLock(g_folders.lock);
	if (folder_turn(path, rel, sizeof(rel), &fresh))
		r = stat(rel, st);
	LWP_MutexUnlock(g_folders.lock);
	return r ? stat(path, st) : 0;
}
