// SPDX-License-Identifier: MIT
// Before the game starts: the settings of the first start, the console's own gamepad as player 1, the mapping of its
// buttons, and the first start in parts. All of it in files the game reads: config.ini in ~/.config/pb and
// assets/gamecontrollerdb.txt.
#include "pbshim.h"
#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

char conf_dir[256];                         // ~/.config/pb
static char ini[300], stages[300];

// A plain black border (0; the others are drawn, blurred or patterned), the plain scaling and no HQ FX: what runs best.
// The volumes all the way up: the game's own are too low for a small speaker. With battlepreview (the game's version)
// the game writes only the stage files that are missing.
static const char first[] =
    "[MISC]\r\nbattlepreview=\"0.7.8c\"\r\n[VIDEO]\r\nfullscreen=\"1\"\r\nbordertype=\"0\"\r\nfxquality=\"0\"\r\nscaling=\"0\"\r\n"
    "[AUDIO]\r\nsfx_volume=\"1\"\r\nvc_volume=\"1\"\r\nbgm_volume=\"1\"\r\n";

static char *whole(const char *path) {
    FILE *f = fopen(path, "r");
    char *s = NULL;
    size_t n = 0;
    if (!f) return NULL;
    if (getdelim(&s, &n, 0, f) < 0) { free(s); s = NULL; }
    fclose(f);
    return s;
}

// The number of the /dev/input/event file of the first gamepad that the firmware made itself (6: muOS-Keys, which takes
// over the real one), else of the first that is not on USB (3) or Bluetooth (5), else of the first one (the RG351P/V's own
// is on USB), else -1. *old is set to -1 when that number is not a gamepad's (any more).
static int own_pad(int *old) {
#ifdef PB_ANDROID
    if (*old < 0 || *old > 3) *old = -1;
    return 0;                   // the touch controls and the first pad (android.c)
#endif
    FILE *f = fopen("/proc/bus/input/devices", "r");
    char l[512];
    int own = 0, made = 0, first = -1, best = -1, any = -1, there = 0;
    while (f && fgets(l, sizeof l, f)) {
        if (!strncmp(l, "I:", 2)) { own = !strstr(l, "Bus=0003") && !strstr(l, "Bus=0005"); made = !!strstr(l, "Bus=0006"); }
        const char *e = strstr(l, "event");
        if (strncmp(l, "H:", 2) || (!strstr(l, " js") && !strstr(l, "=js")) || !e) continue;
        int n = atoi(e + 5);
        if (made && first < 0) first = n;
        if (own && best < 0) best = n;
        if (any < 0) any = n;
        there |= n == *old;
    }
    if (f) fclose(f);
    if (!there) *old = -1;
    return first >= 0 ? first : best >= 0 ? best : any;
}

// Player 1 plays with the console's pad. The game keeps the number of the pad's event file, which can be another one after
// a restart. A second pad that the player chose stays, while it is there.
static void player1(void) {
    char *s = whole(ini), *next;
    int in = 0, done = 0, type = -1, number = -1;
    if (!s) return;
    for (const char *l = s; l; l = (l = strchr(l, '\n')) ? l + 1 : NULL) {
        if (*l == '[') in = !strncmp(l, "[PLAYER1]", 9);
        if (!strncmp(l, "new_input=\"1\"", 13)) done = 1;
        if (in) { sscanf(l, "type=\"%d", &type); sscanf(l, "type2=\"%d", &number); }
    }
    int was = number, pad = own_pad(&number);
    char tmp[310];
    FILE *f;
    if (pad < 0 || (done && (type != 2 || number >= 0))) { free(s); return; }
    snprintf(tmp, sizeof tmp, "%s.new", ini);
    if (!(f = fopen(tmp, "w"))) { free(s); return; }
    in = 0;
    for (char *l = s; *l; l = next) {
        next = strchr(l, '\n');
        next = next ? next + 1 : l + strlen(l);
        if (*l == '[') in = !strncmp(l, "[PLAYER1]", 9) ? 1 : !strncmp(l, "[INPUT]", 7) ? 2 : 0;
        if (done && in == 1 && !strncmp(l, "type2=", 6)) fprintf(f, "type2=\"%d\"\r\n", pad);
        else if (done || !in) fwrite(l, 1, (size_t)(next - l), f);
    }
    if (!done) {
        // down, right, up, left (the left stick; input.c adds the direction keys), START, A, B, C, D, L, R
        static const int key[] = {-4, -1, -5, -2, 9, 0, 1, 3, 2, 4, 5};
        fprintf(f, "[PLAYER1]\r\ntype=\"2\"\r\ntype2=\"%d\"\r\nsensitivity=\"0.30\"\r\n", pad);
        for (int i = 0; i < 11; i++) fprintf(f, "key%d_0=\"%d\"\r\n", i, key[i]);
        fprintf(f, "[INPUT]\r\nnew_input=\"1\"\r\n");
    }
    free(s);
    if (!fclose(f) && !rename(tmp, ini)) LOG("player 1: gamepad %d (was %d)", pad, done ? was : -1);
}

#ifdef PB_ANDROID
// The app's other pads are the other players. Only those that are there: with a section of its own a player counts as a
// person in every local battle. Settings that the user made for something else than our pads stay.
static void other_players(void) {
    static const int key[] = {-4, -1, -5, -2, 9, 0, 1, 3, 2, 4, 5};
    const char *e = getenv("PB_PADS");
    int pads = e ? atoi(e) : 1, had = 0, drop = 0;
    char *s = whole(ini), *next, tmp[310], ours[24];
    snprintf(tmp, sizeof tmp, "%s.new", ini);
    FILE *f = s ? fopen(tmp, "w") : NULL;
    for (char *l = s; f && *l; l = next) {
        next = strchr(l, '\n');
        next = next ? next + 1 : l + strlen(l);
        if (*l == '[') {
            int n = !strncmp(l, "[PLAYER", 7) ? atoi(l + 7) : 0;
            char *end = strstr(next, "\n["), *type = strstr(next, "type=\"2\""), *number;
            snprintf(ours, sizeof ours, "type2=\"%d\"", n - 1);
            number = strstr(next, ours);
            drop = n >= 2 && n <= 4 && n > pads && type && number && (!end || (type < end && number < end));
            if (n >= 2 && n <= 4 && !drop) had |= 1 << n;
        }
        if (!drop) fwrite(l, 1, (size_t)(next - l), f);
    }
    for (int n = 2; f && n <= pads && n <= 4; n++) if (!(had >> n & 1)) {
        fprintf(f, "[PLAYER%d]\r\ntype=\"2\"\r\ntype2=\"%d\"\r\nsensitivity=\"0.30\"\r\n", n, n - 1);
        for (int i = 0; i < 11; i++) fprintf(f, "key%d_0=\"%d\"\r\n", i, key[i]);
    }
    free(s);
    if (f && !fclose(f)) rename(tmp, ini);
}
#endif

// The runner needs a mapping of the pad: without one a stick at rest counts as half pushed. It is SDL's, as the firmware
// gives it, without the checksum of the name that SDL puts in the id (its second four digits). The first of each id counts.
static void mapping_file(void) {
    const char *env = getenv("SDL_GAMECONTROLLERCONFIG"), *name = getenv("SDL_GAMECONTROLLERCONFIG_FILE");
    char *file = name ? whole(name) : NULL;
    const char *from[2] = {env ? env : "", file ? file : ""};
    FILE *f = fopen("assets/gamecontrollerdb.txt", "w");
    for (int i = 0; f && i < 2; i++)
        for (const char *l = from[i]; *l;) {
            size_t n = strcspn(l, "\n");
            if (n > 33 && strspn(l, "0123456789abcdef") == 32 && l[32] == ',') {
                fprintf(f, "%.4s0000%.*s", l, (int)n - 8, l + 8);
                // no stick: input.c makes one of the direction keys
                const char *x = strstr(l, ",leftx:");
                if (!x || x > l + n) fprintf(f, "%sleftx:a0,lefty:a1,", l[n - 1] == ',' ? "" : ",");
                fprintf(f, "\n");
            }
            l += n + (l[n] == '\n');
        }
    if (f) fclose(f);
    free(file);
}

// At the first start the game goes through its 819 stages and writes a file on each one for the previews.
// It never gives back what that takes, about 1 MB a stage: more than a 1 GB console has. So this is done in three
// parts: when a part is there, the game starts again in the same process, and next_stage() (patch.c) goes on.
#define STAGES 819
char previews_dir[300];                     // set while there are stages to do
static int want;
static int count(void) {
    DIR *d = opendir(stages);
    int n = 0;
    if (!d) return 0;
    for (struct dirent *e; (e = readdir(d));) n += e->d_name[0] != '.';
    closedir(d);
    return n;
}
void setup_step(void) {
    static int steps_to;
#ifdef PB_ANDROID
    host_step();
#endif
    if (!want || steps_to-- > 0) return;
    steps_to = 10;                          // the directory is read six times a second
    int n = count();
    if (n < want) return;
    LOG("%d stages are done: the game starts again", n);
    pid_t p = fork();                       // the end of this copy writes box64's cache
    if (!p) _exit(0);
    if (p > 0) waitpid(p, NULL, 0);
    const char *host = getenv("PB_HOST_FD");
    for (int fd = 3; fd < 256; fd++) if (!host || fd != atoi(host)) fcntl(fd, F_SETFD, FD_CLOEXEC);
    char *const argv[] = {(char *)"./pb", NULL};
    execv("/proc/self/exe", argv);
    LOG("could not start again");
    want = 0;
}

void setup(void) {
    const char *home = getenv("HOME");
    char config[256];
    snprintf(config, sizeof config, "%s/.config", home ? home : "/root");
    snprintf(conf_dir, sizeof conf_dir, "%.240s/pb", config);
    snprintf(ini, sizeof ini, "%s/config.ini", conf_dir);
    snprintf(stages, sizeof stages, "%s/layoutprev2", conf_dir);
    mkdir(config, 0755);
    mkdir(conf_dir, 0755);
    struct stat s;
    if (stat(ini, &s) || !s.st_size) {
        FILE *f = fopen(ini, "w");
        if (f) { fputs(first, f); fclose(f); }
    }
    player1();
#ifdef PB_ANDROID
    other_players();
#endif
    mapping_file();
    int n = count();
    const char *had = getenv("PBSHIM_HAD");         // a part that added nothing is the last one: no endless starts
    if (n >= STAGES || (had && atoi(had) >= n)) return;
    char now[16];
    snprintf(now, sizeof now, "%d", n);
    setenv("PBSHIM_HAD", now, 1);
    want = n + STAGES / 3 < STAGES ? n + STAGES / 3 : STAGES;
    snprintf(previews_dir, sizeof previews_dir, "%s", stages);
}
