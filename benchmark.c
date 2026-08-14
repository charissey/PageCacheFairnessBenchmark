/*
 * benchmark.c — Page-Cache Fairness Benchmark harness.
 *
 * Pairs a latency-sensitive victim (Tenant A / client1_steady) against a noisy
 * neighbor (Tenant B / client2_noisy) under cgroup v2 and measures A's p99
 * read latency, decomposing the spike into:
 *   Mechanism 1 — LRU eviction / refaults (clean scan)
 *   Mechanism 2 — eviction + dirty writeback contention (buffered writer)
 *
 * This file drives fio, sets up cgroups, samples pressure/dirty-page state,
 * and snapshots per-cgroup memory.stat + io.stat before/after each phase.
 *
 * Optional bpftrace debug: entry counts (psi_memstall_enter + sched_switch
 *   in_iowait), on by default; disable with --no-bpftrace. Primary PSI metrics
 *   remain memory.pressure / io.pressure duration deltas; entry counts are
 *   not miss rates. Skipped cleanly if bpftrace/root/BTF are unavailable.
 *
 * Platform: cgroups, PSI, memory.stat, and /proc/vmstat require Linux
 * (cgroup v2). macOS is build-only; the sampler/cgroup paths no-op there.
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdbool.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <dirent.h>
#include <time.h>

#define MAX_PHASES        16
#define MAX_CLIENTS       16
#define MAX_CGROUPS       16
#define MAX_STR           256
#define MAX_CMD           4096
#define SAMPLE_INTERVAL_S 1

/* ------------------------------------------------------------------ *
 * Configuration model
 * ------------------------------------------------------------------ */

typedef struct {
    bool  present;                    /* was this phase defined at all?      */
    char  pattern[MAX_STR];           /* randread/read/randwrite/write/randrw*/
    char  block_size[MAX_STR];        /* e.g. 4k, 1M                         */
    char  ioengine[MAX_STR];          /* libaio, sync, ...                   */
    int   rate_iops;                  /* 0 = unlimited                       */
    int   iodepth;
    int   numjobs;
    int   runtime;                    /* seconds                             */
    int   rwmixread;                  /* for randrw; -1 = unset              */

    /* read a fixed amount then stop (not time_based); "" = unset */
    char  io_size[MAX_STR];           /* e.g. 1G -> fio --io_size            */
    char  rate_bw[MAX_STR];           /* bandwidth cap e.g. 100m -> --rate   */

    /* victim access-distribution skew */
    char  random_distribution[MAX_STR]; /* "" or e.g. "zipf:1.2"             */

    /* flush cadence for checkpoint / WAL B variants */
    int   fdatasync;                  /* fdatasync every N ops; 0 = unset    */
    int   fsync;                      /* fsync every N ops; 0 = unset        */
} PhaseConfig;

typedef struct {
    char        name[MAX_STR];
    char        description[MAX_STR];
    char        file_size[MAX_STR];   /* e.g. 1G, 8G                         */
    int         num_phases;
    PhaseConfig phases[MAX_PHASES];
} ClientConfig;

typedef struct {
    char cgroup_name[MAX_STR];        /* section key -> cgroup leaf name     */
    char section[MAX_STR];            /* ini section name                    */
    char memory_max[MAX_STR];         /* "" if unset                         */
    char memory_low[MAX_STR];         /* "" if unset                         */
    char memory_min[MAX_STR];         /* "" if unset                         */
    char io_weight[MAX_STR];          /* "" if unset                         */
} CgroupConfig;

typedef struct {
    ClientConfig clients[MAX_CLIENTS];
    int          num_clients;
} Config;

/* ------------------------------------------------------------------ *
 * Global options
 * ------------------------------------------------------------------ */

typedef enum { MODE_BOTH, MODE_CACHED, MODE_DIRECT } CacheMode;

static struct {
    const char *config_path;
    const char *cgroup_config_path;
    const char *output_dir;
    CacheMode   mode;
    bool        verbose;
    bool        use_cgroups;
    bool        use_psi;
    bool        use_bpftrace;      /* debug: memstall/iowait entry counts (default on) */
    bool        drop_once;         /* drop page cache before phase 0 only, then let it persist */
} opt = {
    .config_path        = "fairness_configs.ini",
    .cgroup_config_path = NULL,
    .output_dir         = "benchmark_results",
    .mode               = MODE_BOTH,
    .verbose            = false,
    .use_cgroups        = true,
    .use_psi            = true,
    .use_bpftrace       = true,
    .drop_once          = false,
};

#define VLOG(...) do { if (opt.verbose) { fprintf(stderr, "[v] " __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)
#define INFO(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } while (0)

static const char CGROUP_ROOT[] = "/sys/fs/cgroup";

/* ------------------------------------------------------------------ *
 * Small helpers
 * ------------------------------------------------------------------ */

static char *trim(char *s) {
    /* trim leading and trailing whitespace */
    while (*s && isspace((unsigned char)*s)) s++;
    if (!*s) return s;
    char *end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char)*end)) *end-- = '\0';
    return s;
}

static bool is_linux(void) {
    /* check if the platform is Linux (required for cgroup v2) */
#ifdef __linux__
    return true;
#else
    return false;
#endif
}

static void ensure_dir(const char *path) {
    /* create the directory if it doesn't exist */
    if (!path || !*path) return;

    char buf[MAX_CMD];
    if (snprintf(buf, sizeof(buf), "%s", path) >= (int)sizeof(buf)) {
        INFO("warning: mkdir path too long: %s", path);
        return;
    }

    size_t len = strlen(buf);
    if (len > 1 && buf[len - 1] == '/')
        buf[len - 1] = '\0';

    for (char *p = buf + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(buf, 0755) != 0 && errno != EEXIST)
            INFO("warning: mkdir %s: %s", buf, strerror(errno));
        *p = '/';
    }
    if (mkdir(buf, 0755) != 0 && errno != EEXIST)
        INFO("warning: mkdir %s: %s", buf, strerror(errno));
}

/* mkdir -p for a subdir under the results dir */
static void ensure_subdir(const char *base, const char *sub, char *out, size_t n) {
    /* builds base/sub and creates the directory into out if it doesn't exist */
    snprintf(out, n, "%s/%s", base, sub);
    ensure_dir(out);
}

/* Flatten cgroup path for result filenames (clients/a -> clients_a). */
static void cgroup_file_label(const char *cg, char *out, size_t n) {
    size_t j = 0;
    for (size_t i = 0; cg[i] && j + 1 < n; i++) {
        char c = cg[i];
        if (c == '/') c = '_';
        out[j++] = c;
    }
    out[j] = '\0';
}

/* ------------------------------------------------------------------ *
 * INI parsing
 * ------------------------------------------------------------------ */

/* Route a "phase_N_key" or bare key onto the right PhaseConfig field. */
static void apply_phase_key(PhaseConfig *p, const char *key, const char *val) {
    if      (!strcmp(key, "pattern"))             snprintf(p->pattern, MAX_STR, "%s", val);
    else if (!strcmp(key, "block_size"))          snprintf(p->block_size, MAX_STR, "%s", val);
    else if (!strcmp(key, "ioengine"))            snprintf(p->ioengine, MAX_STR, "%s", val);
    else if (!strcmp(key, "rate_iops"))           p->rate_iops = atoi(val);
    else if (!strcmp(key, "iodepth"))             p->iodepth   = atoi(val);
    else if (!strcmp(key, "numjobs"))             p->numjobs   = atoi(val);
    else if (!strcmp(key, "runtime"))             p->runtime   = atoi(val);
    else if (!strcmp(key, "rwmixread"))           p->rwmixread = atoi(val);
    else if (!strcmp(key, "io_size"))             snprintf(p->io_size, MAX_STR, "%s", val);
    else if (!strcmp(key, "rate_bw"))             snprintf(p->rate_bw, MAX_STR, "%s", val);
    /* victim access-distribution skew */
    else if (!strcmp(key, "random_distribution")) snprintf(p->random_distribution, MAX_STR, "%s", val);
    /* flush cadence for checkpoint / WAL B variants */
    else if (!strcmp(key, "fdatasync"))           p->fdatasync = atoi(val);
    else if (!strcmp(key, "fsync"))               p->fsync     = atoi(val);
    else VLOG("unknown phase key '%s' (ignored)", key);
    p->present = true;
}

static void init_phase(PhaseConfig *p) {
    /* default values */
    memset(p, 0, sizeof(*p));
    p->rwmixread = -1;
    p->iodepth   = 1;
    p->numjobs   = 1;
    p->runtime   = 60;
    snprintf(p->pattern, MAX_STR, "randread");
    snprintf(p->block_size, MAX_STR, "4k");
    snprintf(p->ioengine, MAX_STR, "libaio");
}

static ClientConfig *find_or_add_client(Config *cfg, const char *name) {
    for (int i = 0; i < cfg->num_clients; i++)
    /* check if the client name already exists and return the client config */
    if (!strcmp(cfg->clients[i].name, name)) return &cfg->clients[i];
    if (cfg->num_clients >= MAX_CLIENTS) {
        INFO("error: too many client sections (max %d)", MAX_CLIENTS);
        exit(1);
    }
    /* add the new client config */
    ClientConfig *c = &cfg->clients[cfg->num_clients++];
    memset(c, 0, sizeof(*c));
    snprintf(c->name, MAX_STR, "%s", name);
    for (int i = 0; i < MAX_PHASES; i++) init_phase(&c->phases[i]);
    return c;
}

static bool parse_config(const char *path, Config *cfg) {
    FILE *f = fopen(path, "r");
    if (!f) { INFO("error: cannot open config '%s': %s", path, strerror(errno)); return false; }

    memset(cfg, 0, sizeof(*cfg));
    char line[1024];
    ClientConfig *cur = NULL;

    while (fgets(line, sizeof(line), f)) {
        char *s = trim(line);
        if (!*s || *s == '#' || *s == ';') continue;

        if (*s == '[') {
            char *end = strchr(s, ']');
            if (!end) continue;
            *end = '\0';
            cur = find_or_add_client(cfg, s + 1);
            continue;
        }
        if (!cur) continue;

        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = trim(s);
        char *val = trim(eq + 1);
        /* strip inline comments */
        char *sc = strchr(val, ';'); if (sc) { *sc = '\0'; val = trim(val); }

        if (!strcmp(key, "description")) { snprintf(cur->description, MAX_STR, "%s", val); continue; }
        if (!strcmp(key, "file_size"))   { snprintf(cur->file_size, MAX_STR, "%s", val); continue; }

        if (!strncmp(key, "phase_", 6)) {
            int idx = atoi(key + 6);
            char *us = strchr(key + 6, '_');
            if (!us || idx < 0 || idx >= MAX_PHASES) { VLOG("bad phase key '%s'", key); continue; }
            apply_phase_key(&cur->phases[idx], us + 1, val);
            if (idx + 1 > cur->num_phases) cur->num_phases = idx + 1;
        } else {
            /* non-phased single-phase shorthand -> phase 0 */
            apply_phase_key(&cur->phases[0], key, val);
            if (cur->num_phases < 1) cur->num_phases = 1;
        }
    }
    fclose(f);
    return true;
}

static ClientConfig *find_client(Config *cfg, const char *name) {
    for (int i = 0; i < cfg->num_clients; i++)
        if (!strcmp(cfg->clients[i].name, name)) return &cfg->clients[i];
    return NULL;
}

/* ------------------------------------------------------------------ *
 * cgroup config parsing (separate ini)
 * ------------------------------------------------------------------ */

typedef struct { CgroupConfig groups[MAX_CGROUPS]; int n; } CgroupSet;

static bool parse_cgroup_config(const char *path, CgroupSet *set) {
    FILE *f = fopen(path, "r");
    if (!f) { INFO("error: cannot open cgroup config '%s': %s", path, strerror(errno)); return false; }

    memset(set, 0, sizeof(*set));
    char line[1024];
    CgroupConfig *cur = NULL;

    while (fgets(line, sizeof(line), f)) {
        char *s = trim(line);
        if (!*s || *s == '#' || *s == ';') continue;
        if (*s == '[') {
            char *end = strchr(s, ']'); if (!end) continue; *end = '\0';
            if (set->n >= MAX_CGROUPS) { INFO("too many cgroups"); break; }
            cur = &set->groups[set->n++];
            memset(cur, 0, sizeof(*cur));
            snprintf(cur->section, MAX_STR, "%s", s + 1);
            snprintf(cur->cgroup_name, MAX_STR, "%s", s + 1); /* default = section */
            continue;
        }
        if (!cur) continue;
        char *eq = strchr(s, '='); if (!eq) continue; *eq = '\0';
        char *key = trim(s), *val = trim(eq + 1);
        char *sc = strchr(val, ';'); if (sc) { *sc = '\0'; val = trim(val); }
        if      (!strcmp(key, "cgroup_name")) snprintf(cur->cgroup_name, MAX_STR, "%s", val);
        else if (!strcmp(key, "memory.max"))  snprintf(cur->memory_max, MAX_STR, "%s", val);
        else if (!strcmp(key, "memory.low"))  snprintf(cur->memory_low, MAX_STR, "%s", val);
        else if (!strcmp(key, "memory.min"))  snprintf(cur->memory_min, MAX_STR, "%s", val);
        else if (!strcmp(key, "io.weight"))   snprintf(cur->io_weight, MAX_STR, "%s", val);
    }
    fclose(f);
    return true;
}

static void write_cgroup_file(const char *cg_path, const char *file, const char *val) {
    if (!val || !*val) return;
    char p[MAX_CMD];
    snprintf(p, sizeof(p), "%s/%s", cg_path, file);
    FILE *f = fopen(p, "w");
    if (!f) { INFO("warning: open %s: %s", p, strerror(errno)); return; }
    fprintf(f, "%s\n", val);
    if (fclose(f) != 0) INFO("warning: write %s: %s", p, strerror(errno));
    VLOG("set %s = %s", p, val);
}

/* Enable the memory + io controllers in a cgroup's subtree_control so that
 * its children expose memory.max / io.weight etc. Best-effort: on many hosts
 * systemd has already delegated these, and a redundant write is harmless. */
static void enable_controllers(const char *cg_path) {
    char p[MAX_CMD];
    snprintf(p, sizeof(p), "%s/cgroup.subtree_control", cg_path);
    FILE *f = fopen(p, "w");
    if (!f) { VLOG("subtree_control %s not writable: %s", p, strerror(errno)); return; }
    fprintf(f, "+memory +io\n");
    if (fclose(f) != 0) VLOG("subtree_control %s write: %s", p, strerror(errno));
    else VLOG("enabled +memory +io in %s", p);
}

/* Count '/' separators so we can destroy deepest leaves before parents. */
static int cgroup_rel_depth(const char *rel) {
    int d = 0;
    for (const char *p = rel; *p; p++)
        if (*p == '/') d++;
    return d;
}

/* Move every member of cg_path into its parent cgroup so rmdir can succeed. */
static void evacuate_cgroup_procs(const char *cg_path) {
    char procs_path[MAX_CMD], parent[MAX_CMD], parent_procs[MAX_CMD];
    if (snprintf(procs_path, sizeof(procs_path), "%s/cgroup.procs", cg_path) >= (int)sizeof(procs_path))
        return;
    if (snprintf(parent, sizeof(parent), "%s", cg_path) >= (int)sizeof(parent))
        return;
    char *slash = strrchr(parent, '/');
    if (!slash || slash == parent) return; /* refuse to evacuate into / */
    *slash = '\0';
    if (snprintf(parent_procs, sizeof(parent_procs), "%s/cgroup.procs", parent) >= (int)sizeof(parent_procs))
        return;

    FILE *f = fopen(procs_path, "r");
    if (!f) return;

    int pids[256];
    int n = 0;
    int pid;
    while (n < (int)(sizeof(pids) / sizeof(pids[0])) && fscanf(f, "%d", &pid) == 1)
        pids[n++] = pid;
    fclose(f);

    for (int i = 0; i < n; i++) {
        FILE *w = fopen(parent_procs, "w");
        if (!w) {
            INFO("warning: cannot move pid %d out of %s: %s", pids[i], cg_path, strerror(errno));
            continue;
        }
        if (fprintf(w, "%d\n", pids[i]) < 0)
            INFO("warning: move pid %d out of %s: %s", pids[i], cg_path, strerror(errno));
        fclose(w);
        VLOG("moved pid %d from %s -> %s", pids[i], cg_path, parent);
    }
}

/* Recursively delete a cgroup directory (children first). Resets lifetime
 * counters such as workingset_refault_file for the next run. */
static bool remove_cgroup_recursive(const char *cg_path) {
    struct stat st;
    if (stat(cg_path, &st) != 0) {
        if (errno == ENOENT) return true;
        INFO("error: stat %s: %s", cg_path, strerror(errno));
        return false;
    }
    if (!S_ISDIR(st.st_mode)) return true;

    DIR *d = opendir(cg_path);
    if (!d) {
        INFO("error: opendir %s: %s", cg_path, strerror(errno));
        return false;
    }
    struct dirent *ent;
    bool ok = true;
    while ((ent = readdir(d)) != NULL) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
        char child[MAX_CMD];
        if (snprintf(child, sizeof(child), "%s/%s", cg_path, ent->d_name) >= (int)sizeof(child)) {
            INFO("error: path too long under %s", cg_path);
            ok = false;
            break;
        }
        if (stat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
            if (!remove_cgroup_recursive(child)) ok = false;
        }
    }
    closedir(d);
    if (!ok) return false;

    evacuate_cgroup_procs(cg_path);
    if (rmdir(cg_path) != 0) {
        if (errno == ENOENT) return true;
        INFO("error: rmdir %s: %s (is a process still in this cgroup?)", cg_path, strerror(errno));
        return false;
    }
    INFO("removed stale cgroup %s", cg_path);
    return true;
}

/* Tear down configured cgroups (deepest first) so the next create starts with
 * fresh memory.stat counters. */
static bool destroy_cgroups(const CgroupSet *set) {
    int order[MAX_CGROUPS];
    for (int i = 0; i < set->n; i++) order[i] = i;
    /* deepest relative paths first */
    for (int i = 0; i < set->n; i++) {
        for (int j = i + 1; j < set->n; j++) {
            if (cgroup_rel_depth(set->groups[order[j]].cgroup_name) >
                cgroup_rel_depth(set->groups[order[i]].cgroup_name)) {
                int tmp = order[i]; order[i] = order[j]; order[j] = tmp;
            }
        }
    }

    bool ok = true;
    for (int k = 0; k < set->n; k++) {
        const CgroupConfig *g = &set->groups[order[k]];
        char path[MAX_CMD];
        if (snprintf(path, sizeof(path), "%s/%s", CGROUP_ROOT, g->cgroup_name) >= (int)sizeof(path)) {
            INFO("error: cgroup path too long: %s/%s", CGROUP_ROOT, g->cgroup_name);
            ok = false;
            continue;
        }
        if (!remove_cgroup_recursive(path)) ok = false;
    }
    return ok;
}

/* mkdir -p for a cgroup path under CGROUP_ROOT, enabling controllers on each
 * intermediate directory top-down (a controller can only be delegated by a
 * parent that already has it). `rel` is the path relative to CGROUP_ROOT. */
static void mkdir_p_cgroup(const char *rel) {
    /* root first: delegate memory+io down into our tree */
    enable_controllers(CGROUP_ROOT);

    char acc[MAX_CMD];
    snprintf(acc, sizeof(acc), "%s", CGROUP_ROOT);

    char work[MAX_STR];
    snprintf(work, sizeof(work), "%s", rel);
    char *save = NULL;
    for (char *tok = strtok_r(work, "/", &save); tok; ) {
        size_t len = strlen(acc);
        snprintf(acc + len, sizeof(acc) - len, "/%s", tok);
        if (mkdir(acc, 0755) != 0 && errno != EEXIST)
            INFO("warning: mkdir cgroup %s: %s", acc, strerror(errno));
        char *next = strtok_r(NULL, "/", &save);
        /* enable controllers on every non-leaf dir so children get the files */
        if (next) enable_controllers(acc);
        tok = next;
    }
}

/* Destroy any leftover cgroups from prior runs, then recreate and apply limits.
 * Fresh cgroup directories reset lifetime counters (e.g. workingset_refault_file). */
static bool setup_cgroups(const CgroupSet *set) {
    if (!is_linux()) { INFO("note: not Linux — skipping cgroup setup"); return true; }

    INFO("resetting cgroups from config (delete + recreate to clear stale counters)");
    if (!destroy_cgroups(set)) {
        INFO("error: failed to remove stale cgroups — kill leftover fio/benchmark "
             "processes and retry");
        return false;
    }

    for (int i = 0; i < set->n; i++) {
        const CgroupConfig *g = &set->groups[i];
        mkdir_p_cgroup(g->cgroup_name);
        char path[MAX_CMD];
        snprintf(path, sizeof(path), "%s/%s", CGROUP_ROOT, g->cgroup_name);
        write_cgroup_file(path, "memory.max", g->memory_max);
        write_cgroup_file(path, "memory.low", g->memory_low);
        write_cgroup_file(path, "memory.min", g->memory_min);
        write_cgroup_file(path, "io.weight",  g->io_weight);
    }
    return true;
}

static const CgroupConfig *cgroup_for_client(const CgroupSet *set, const char *client) {
    for (int i = 0; i < set->n; i++)
        if (!strcmp(set->groups[i].section, client)) return &set->groups[i];
    return NULL;
}

/* ------------------------------------------------------------------ *
 * memory.stat snapshots + workingset_refault_file delta
 * ------------------------------------------------------------------ */

static long read_memstat_field(const char *cgroup_name, const char *field) {
    if (!is_linux()) return -1;
    char p[MAX_CMD];
    snprintf(p, sizeof(p), "%s/%s/memory.stat", CGROUP_ROOT, cgroup_name);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    char key[128]; long val;
    long found = -1;
    while (fscanf(f, "%127s %ld", key, &val) == 2)
        if (!strcmp(key, field)) { found = val; break; }
    fclose(f);
    return found;
}

/* Read a single-integer cgroup control file, e.g. memory.current. */
static long read_cgroup_scalar(const char *cgroup_name, const char *filename) {
    if (!is_linux()) return -1;
    char p[MAX_CMD];
    snprintf(p, sizeof(p), "%s/%s/%s", CGROUP_ROOT, cgroup_name, filename);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    long val;
    long found = (fscanf(f, "%ld", &val) == 1) ? val : -1;
    fclose(f);
    return found;
}

/* Sum completed read IOs (rios) across all devices in cgroup io.stat.
 * Returns 0 if the file exists but lists no devices yet; -1 if unreadable. */
static long read_iostat_rios(const char *cgroup_name) {
    if (!is_linux()) return -1;
    char p[MAX_CMD];
    snprintf(p, sizeof(p), "%s/%s/io.stat", CGROUP_ROOT, cgroup_name);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    long total = 0;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char *save = NULL;
        char *tok = strtok_r(line, " \t\n", &save); /* maj:min */
        if (!tok) continue;
        while ((tok = strtok_r(NULL, " \t\n", &save)) != NULL) {
            if (!strncmp(tok, "rios=", 5))
                total += strtol(tok + 5, NULL, 10);
        }
    }
    fclose(f);
    return total;
}

/* Append a before/after memstat row to memstat/<client>_<mode>.csv
 *
 *   prev_refault : previous phase-"before" absolute refault (for per-phase delta)
 *   base_refault : run-start absolute refault (for cumulative total per phase);
 *                  pass -1 to leave the total column as -1.
 */
static void record_memstat(const char *cgroup_name, const char *client,
                           const char *mode, int phase, const char *when,
                           long prev_refault, long *out_refault,
                           long prev_memcur, long *out_memcur,
                           long base_refault,
                           long prev_pgfault, long *out_pgfault,
                           long prev_pgmajfault, long *out_pgmajfault,
                           long prev_rios, long *out_rios,
                           long prev_file, long *out_file) {
    long refault = read_memstat_field(cgroup_name, "workingset_refault_file");
    if (out_refault) *out_refault = refault;
    long memcur = read_cgroup_scalar(cgroup_name, "memory.current");
    if (out_memcur) *out_memcur = memcur;

    /* cgroup memory.stat page-fault counters (cumulative) */
    long pgfault = read_memstat_field(cgroup_name, "pgfault");
    if (out_pgfault) *out_pgfault = pgfault;
    long pgmajfault = read_memstat_field(cgroup_name, "pgmajfault");
    if (out_pgmajfault) *out_pgmajfault = pgmajfault;

    /* cgroup memory.stat file = page-cache bytes charged to this cgroup */
    long file_bytes = read_memstat_field(cgroup_name, "file");
    if (out_file) *out_file = file_bytes;

    /* cgroup io.stat completed read IOs (summed across devices) */
    long rios = read_iostat_rios(cgroup_name);
    if (out_rios) *out_rios = rios;

    char dir[MAX_CMD], path[MAX_CMD];
    ensure_subdir(opt.output_dir, "memstat", dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/%s_%s.csv", dir, client, mode);

    bool exists = access(path, F_OK) == 0;
    FILE *f = fopen(path, "a");
    if (!f) { INFO("warning: memstat csv %s: %s", path, strerror(errno)); return; }
    if (!exists)
        fprintf(f, "phase,when,wall_time,workingset_refault_file,"
                   "workingset_refault_file_delta,workingset_refault_file_total,"
                   "memory_current_bytes,memory_current_bytes_delta,"
                   "pgfault,pgfault_delta,pgmajfault,pgmajfault_delta,"
                   "rios,rios_delta,file_bytes,file_bytes_delta\n");
    bool is_after = when && !strcmp(when, "after");
    long delta = (is_after && prev_refault >= 0 && refault >= 0)
                     ? refault - prev_refault : -1;
    /* cumulative refaults for this run through this snapshot (>=0 only when a
     * run-start baseline was captured and the counter is readable) */
    long total = (base_refault >= 0 && refault >= 0) ? refault - base_refault : -1;
    long memdelta = (is_after && prev_memcur >= 0 && memcur >= 0)
                     ? memcur - prev_memcur : -1;
    long pgfdelta = (is_after && prev_pgfault >= 0 && pgfault >= 0)
                     ? pgfault - prev_pgfault : -1;
    long pgmajdelta = (is_after && prev_pgmajfault >= 0 && pgmajfault >= 0)
                     ? pgmajfault - prev_pgmajfault : -1;
    long riosdelta = (is_after && prev_rios >= 0 && rios >= 0)
                     ? rios - prev_rios : -1;
    long filedelta = (is_after && prev_file >= 0 && file_bytes >= 0)
                     ? file_bytes - prev_file : -1;
    fprintf(f, "%d,%s,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld\n",
            phase, when, (long)time(NULL), refault, delta, total, memcur, memdelta,
            pgfault, pgfdelta, pgmajfault, pgmajdelta, rios, riosdelta,
            file_bytes, filedelta);
    fclose(f);
}

/* ------------------------------------------------------------------ *
 * Telemetry sampler: /proc/vmstat + per-cgroup file_dirty,
 * plus per-cgroup PSI (memory.pressure / io.pressure) time series.
 * ------------------------------------------------------------------ */

static volatile sig_atomic_t sampler_stop = 0;
static void sampler_sig(int sig) { (void)sig; sampler_stop = 1; }

/* System-wide memory counters
 * nr_dirty: number of pages changes but not yet flushed to disk
 * nr_writeback: number of pages actively flushed to disk
 * pgpgin: number of pages read from disk
 * pgscan_kswapd: number of pages scanned in the LRU list for eviction
 */
static long read_vmstat_field(const char *field) {
    FILE *f = fopen("/proc/vmstat", "r");
    if (!f) return -1;
    char key[128]; long val, found = -1;
    while (fscanf(f, "%127s %ld", key, &val) == 2)
        if (!strcmp(key, field)) { found = val; break; }
    fclose(f);
    return found;
}

/* Parse "some avg10=.. avg60=.. avg300=.. total=N" from a PSI file and return
 * the `some` cumulative total (microseconds stalled). -1 on failure. */
static long read_psi_total(const char *cgroup_name, const char *resource) {
    char p[MAX_CMD];
    snprintf(p, sizeof(p), "%s/%s/%s.pressure", CGROUP_ROOT, cgroup_name, resource);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    char line[512];
    long total = -1;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "some", 4) == 0) {
            char *t = strstr(line, "total=");
            if (t) total = atol(t + 6);
            break;
        }
    }
    fclose(f);
    return total;
}

/*
 * Runs in a forked child. Every SAMPLE_INTERVAL_S seconds appends:
 *   dirty/vmstat_<mode>.csv       : ts, nr_dirty, nr_writeback, pgpgin, pgscan_kswapd
 *   dirty/<cg>_<mode>_dirty.csv   : ts, file_dirty, file_writeback (per cgroup;
 *                                    cgroup path slashes -> underscores in name)
 *   psi/<cg>_<mode>.csv           : ts, wall_time, mem_some_total_us, io_some_total_us
 * Exits on SIGTERM/SIGINT.
 */
static void run_sampler(const char *mode, char cgroup_names[][MAX_STR], int n_cg) {
    signal(SIGTERM, sampler_sig);
    signal(SIGINT,  sampler_sig);

    char psi_dir[MAX_CMD], dirty_dir[MAX_CMD];
    ensure_subdir(opt.output_dir, "psi",   psi_dir,   sizeof(psi_dir));
    ensure_subdir(opt.output_dir, "dirty", dirty_dir, sizeof(dirty_dir));

    char vmstat_path[MAX_CMD];
    snprintf(vmstat_path, sizeof(vmstat_path), "%s/vmstat_%s.csv", dirty_dir, mode);
    FILE *vf = fopen(vmstat_path, "w");
    if (vf) fprintf(vf, "ts,nr_dirty,nr_writeback,pgpgin,pgscan_kswapd\n");

    /* one file_dirty CSV + one PSI CSV per cgroup */
    FILE *cgf[MAX_CGROUPS] = {0};
    FILE *psf[MAX_CGROUPS] = {0};
    for (int i = 0; i < n_cg && i < MAX_CGROUPS; i++) {
        char label[MAX_STR];
        cgroup_file_label(cgroup_names[i], label, sizeof(label));
        char p[MAX_CMD];
        snprintf(p, sizeof(p), "%s/%s_%s_dirty.csv", dirty_dir, label, mode);
        cgf[i] = fopen(p, "w");
        if (cgf[i]) fprintf(cgf[i], "ts,file_dirty,file_writeback\n");
        else VLOG("could not open dirty csv %s: %s", p, strerror(errno));

        if (opt.use_psi) {
            snprintf(p, sizeof(p), "%s/%s_%s.csv", psi_dir, label, mode);
            psf[i] = fopen(p, "w");
            if (psf[i]) fprintf(psf[i], "ts,wall_time,mem_some_total_us,io_some_total_us\n");
            else VLOG("could not open psi csv %s: %s", p, strerror(errno));
        }
    }

    long ts = 0;
    while (!sampler_stop) {
        long wall = (long)time(NULL);
        long nd = read_vmstat_field("nr_dirty");
        long nw = read_vmstat_field("nr_writeback");
        long pi = read_vmstat_field("pgpgin");
        long pk = read_vmstat_field("pgscan_kswapd");
        if (vf) { fprintf(vf, "%ld,%ld,%ld,%ld,%ld\n", ts, nd, nw, pi, pk); fflush(vf); }

        for (int i = 0; i < n_cg && i < MAX_CGROUPS; i++) {
            if (cgf[i]) {
                long fd = read_memstat_field(cgroup_names[i], "file_dirty");
                long fw = read_memstat_field(cgroup_names[i], "file_writeback");
                fprintf(cgf[i], "%ld,%ld,%ld\n", ts, fd, fw);
                fflush(cgf[i]);
            }
            if (psf[i]) {
                long mem = read_psi_total(cgroup_names[i], "memory");
                long io  = read_psi_total(cgroup_names[i], "io");
                fprintf(psf[i], "%ld,%ld,%ld,%ld\n", ts, wall, mem, io);
                fflush(psf[i]);
            }
        }
        sleep(SAMPLE_INTERVAL_S);
        ts += SAMPLE_INTERVAL_S;
    }
    if (vf) fclose(vf);
    for (int i = 0; i < n_cg; i++) { if (cgf[i]) fclose(cgf[i]); if (psf[i]) fclose(psf[i]); }
    _exit(0);
}

/* fork a child process to sample /proc/vmstat, memory.stat, and PSI */
static pid_t start_sampler(const char *mode, char cgroup_names[][MAX_STR], int n_cg) {
    if (!is_linux()) { VLOG("sampler skipped (not Linux)"); return -1; }
    pid_t pid = fork();
    if (pid == 0) { run_sampler(mode, cgroup_names, n_cg); _exit(0); }
    if (pid < 0) INFO("warning: fork sampler: %s", strerror(errno));
    return pid;
}

static void stop_sampler(pid_t pid) {
    if (pid <= 0) return;
    kill(pid, SIGTERM);
    waitpid(pid, NULL, 0);
}

/* ------------------------------------------------------------------ *
 * iostat -dx logger (device read/write latency + queue depth)
 * ------------------------------------------------------------------ */

static pid_t start_iostat(const char *mode) {
    if (!is_linux()) { VLOG("iostat skipped (not Linux)"); return -1; }
    char dir[MAX_CMD], path[MAX_CMD], cmd[MAX_CMD];
    ensure_subdir(opt.output_dir, "iostat", dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/run_%s.iostat", dir, mode);

    /* Record iostat's own start time so analysis can map each 1s report
     * (report 0 is the since-boot average; reports 1..N are the 1s
     * intervals) back to a wall-clock time and line it up against the
     * per-phase before/after wall_time in memstat CSV files. */
    char ts_path[MAX_CMD];
    snprintf(ts_path, sizeof(ts_path), "%s/run_%s.start_ts", dir, mode);
    FILE *tf = fopen(ts_path, "w");
    if (tf) { fprintf(tf, "%ld\n", (long)time(NULL)); fclose(tf); }

    /* iostat -dx 1 : extended device stats every second, redirected to file */
    snprintf(cmd, sizeof(cmd), "exec iostat -dx 1 > '%s' 2>/dev/null", path);

    pid_t pid = fork();
    if (pid == 0) {
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    if (pid < 0) INFO("warning: fork iostat: %s", strerror(errno));
    else VLOG("iostat -dx 1 -> %s", path);
    return pid;
}

static void stop_iostat(pid_t pid) {
    if (pid <= 0) return;
    kill(pid, SIGTERM);
    waitpid(pid, NULL, 0);
}

/* ------------------------------------------------------------------ *
 * Optional bpftrace debug: memstall / iowait entry counts per cgroup
 *
 * Counts stall-*entry* events (not duration, not cache misses). Primary
 * PSI metrics remain memory.pressure / io.pressure some-total deltas.
 * On by default; disable with --no-bpftrace. Skipped if bpftrace missing,
 * not root, or no cgroups. Requires kernel symbols for psi_memstall_enter
 * and BTF for task_struct->in_iowait.
 * ------------------------------------------------------------------ */

/* cgroup v2 id ≈ directory inode; matches bpftrace's `cgroup` builtin. */
static long read_cgroup_id(const char *cgroup_name) {
    char p[MAX_CMD];
    struct stat st;
    snprintf(p, sizeof(p), "%s/%s", CGROUP_ROOT, cgroup_name);
    if (stat(p, &st) != 0) return -1;
    return (long)st.st_ino;
}

static bool bpftrace_on_path(void) {
    return system("command -v bpftrace >/dev/null 2>&1") == 0;
}

/*
 * Write psi_entries/probe_<mode>.bt and start bpftrace, appending CSV rows:
 *   ts,client,memstall_entries,iowait_entries
 * Counters are cumulative from bpftrace start (no per-second clear) so
 * analysis can take before/after deltas using memstat phase wall_times.
 */
static pid_t start_bpftrace(const char *mode,
                            char client_names[][MAX_STR],
                            char cgroup_names[][MAX_STR],
                            int n) {
    if (!opt.use_bpftrace) return -1;
    if (!is_linux()) { VLOG("bpftrace skipped (not Linux)"); return -1; }
    if (n <= 0) {
        INFO("warning: bpftrace needs cgroups; skipping entry-count tracing");
        return -1;
    }
    if (geteuid() != 0) {
        INFO("warning: bpftrace requires root; skipping entry-count tracing");
        return -1;
    }
    if (!bpftrace_on_path()) {
        INFO("warning: bpftrace not found on PATH; skipping entry-count tracing");
        return -1;
    }

    long ids[MAX_CGROUPS];
    for (int i = 0; i < n; i++) {
        ids[i] = read_cgroup_id(cgroup_names[i]);
        if (ids[i] < 0) {
            INFO("warning: cannot stat cgroup %s for bpftrace; skipping", cgroup_names[i]);
            return -1;
        }
        VLOG("bpftrace cgroup %s (%s) id=%ld", client_names[i], cgroup_names[i], ids[i]);
    }

    char dir[MAX_CMD], script[MAX_CMD], csv[MAX_CMD], idmap[MAX_CMD], errpath[MAX_CMD];
    ensure_subdir(opt.output_dir, "psi_entries", dir, sizeof(dir));
    snprintf(script, sizeof(script), "%s/probe_%s.bt", dir, mode);
    snprintf(csv, sizeof(csv), "%s/run_%s.csv", dir, mode);
    snprintf(idmap, sizeof(idmap), "%s/cgroup_ids_%s.txt", dir, mode);
    snprintf(errpath, sizeof(errpath), "%s/run_%s.err", dir, mode);

    FILE *idf = fopen(idmap, "w");
    if (idf) {
        for (int i = 0; i < n; i++)
            fprintf(idf, "%s %s %ld\n", client_names[i], cgroup_names[i], ids[i]);
        fclose(idf);
    }

    FILE *bf = fopen(script, "w");
    if (!bf) {
        INFO("warning: cannot write bpftrace script %s: %s", script, strerror(errno));
        return -1;
    }
    fprintf(bf, "/* auto-generated by benchmark --bpftrace; debug entry counts only */\n");
    for (int i = 0; i < n; i++) {
        // Every time a memstall event occurs, increment the memstall counter for this cgroup
        fprintf(bf,
                "kprobe:psi_memstall_enter\n"
                "/cgroup == %ld/\n"
                "{\n"
                "  @memstall%d += 1;\n"
                "}\n\n",
                ids[i], i);
    }
    // Every time a task enters iowait, increment the iowait counter for the corresponding cgroup
    fprintf(bf, "tracepoint:sched:sched_switch\n{\n");
    fprintf(bf, "  $t = (struct task_struct *)curtask;\n");
    fprintf(bf, "  if ($t->in_iowait == 1) {\n");
    for (int i = 0; i < n; i++) {
        fprintf(bf,
                "    if (cgroup == %ld) { @iowait%d += 1; }\n",
                ids[i], i);
    }
    fprintf(bf, "  }\n}\n\n");
    // Every second, print the timestamp, client name, and cumulative memstall and iowait counts for each cgroup
    fprintf(bf, "interval:s:1\n{\n");
    for (int i = 0; i < n; i++) {
        /* wall-clock epoch for alignment with memstat phase wall_time */
        fprintf(bf, "  time(\"%%s,\");\n");
        fprintf(bf,
                "  printf(\"%s,%%lld,%%lld\\n\", @memstall%d, @iowait%d);\n",
                client_names[i], i, i);
    }
    fprintf(bf, "}\n");
    fclose(bf);

    FILE *cf = fopen(csv, "w");
    if (!cf) {
        INFO("warning: cannot write %s: %s", csv, strerror(errno));
        return -1;
    }
    fprintf(cf, "ts,client,memstall_entries,iowait_entries\n");
    fclose(cf);

    /* bpftrace script example:
     * auto-generated by benchmark --bpftrace; debug entry counts only
     * kprobe:psi_memstall_enter
     * /cgroup == cgroup_id_1/
     * {
     *   @memstall0 += 1;
     * }
     *
     * kprobe:psi_memstall_enter
     * /cgroup == cgroup_id_2/
     * {
     *   @memstall1 += 1;
     * }
     *
     * tracepoint:sched:sched_switch
     * {
     *   $t = (struct task_struct *)curtask;
     *   if ($t->in_iowait == 1) {
     *     if (cgroup == cgroup_id_1) { @iowait0 += 1; }
     *     if (cgroup == cgroup_id_2) { @iowait1 += 1; }
     *   }
     * }
     *
     * interval:s:1
     * {
     *   time("%s,");
     *   printf("client1_steady,%lld,%lld\n", @memstall0, @iowait0);
     *   time("%s,");
     *   printf("client2_noisy,%lld,%lld\n", @memstall1, @iowait1);
     * }
     */
    char cmd[MAX_CMD];
    snprintf(cmd, sizeof(cmd),
             "exec bpftrace '%s' >> '%s' 2>'%s'", script, csv, errpath);

    pid_t pid = fork();
    if (pid == 0) {
        /* child: execute the bpftrace command */
        // runs bpftrace results/.../psi_entries/probe_<mode>.bt >> run_<mode>.csv 2> run_<mode>.err
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    if (pid < 0) {
        INFO("warning: fork bpftrace: %s", strerror(errno));
        return -1;
    }
    /* brief settle so the first interval sample isn't empty of attachment */
    sleep(1);
    INFO("bpftrace debug tracing -> %s (probe %s)", csv, script);
    return pid;
}

static void stop_bpftrace(pid_t pid) {
    if (pid <= 0) return;
    kill(pid, SIGINT);
    waitpid(pid, NULL, 0);
}

/* ------------------------------------------------------------------ *
 * fio command builder
 * ------------------------------------------------------------------ */

/* Append "arg" to cmd buffer, guarding against overflow. */
static void append(char *cmd, size_t cap, const char *fmt, ...) {
    size_t len = strlen(cmd);
    va_list ap; va_start(ap, fmt);
    vsnprintf(cmd + len, cap - len, fmt, ap);
    va_end(ap);
}

/*
 * Build the fio command line for one client phase.
 *   json_out : path to write --output (fio JSON) for this phase
 *   cached   : true -> buffered (direct=0); false -> direct=1 (no cache)
 *   cg_path  : cgroup dir to place fio in via --cgroup style; may be NULL
 */
static void build_fio_cmd(char *cmd, size_t cap, const ClientConfig *c,
                          const PhaseConfig *p, const char *test_file,
                          const char *json_out, bool cached) {
    cmd[0] = '\0';
    append(cmd, cap, "fio");
    append(cmd, cap, " --name=%s_p%d", c->name, (int)(p - c->phases));
    append(cmd, cap, " --filename=%s", test_file);
    append(cmd, cap, " --size=%s", c->file_size);
    append(cmd, cap, " --rw=%s", p->pattern);
    append(cmd, cap, " --bs=%s", p->block_size);
    append(cmd, cap, " --ioengine=%s", p->ioengine);
    append(cmd, cap, " --iodepth=%d", p->iodepth);
    append(cmd, cap, " --numjobs=%d", p->numjobs);
    if (p->io_size[0]) {
        /* read a fixed amount once then stop; runtime (if set) is a ceiling */
        append(cmd, cap, " --io_size=%s", p->io_size);
        if (p->runtime > 0) append(cmd, cap, " --runtime=%d", p->runtime);
    } else {
        /* read for a fixed time */
        append(cmd, cap, " --runtime=%d --time_based", p->runtime);
    }
    append(cmd, cap, " --direct=%d", cached ? 0 : 1);
    /* Cached mode: keep page cache across phases so --drop-once works.
     * fio defaults to invalidate=1 (FADV_DONTNEED at job start), which
     * would wipe the warm set every phase. */
    if (cached) append(cmd, cap, " --invalidate=0");
    append(cmd, cap, " --group_reporting");

    /* bandwidth cap */
    if (p->rate_bw[0])    append(cmd, cap, " --rate=%s", p->rate_bw);
    /* IOPS cap */
    if (p->rate_iops > 0) append(cmd, cap, " --rate_iops=%d", p->rate_iops);
    if (p->rwmixread >= 0 && strstr(p->pattern, "rw"))
        append(cmd, cap, " --rwmixread=%d", p->rwmixread);

    /* victim access-distribution skew (zipf/pareto/normal) */
    if (p->random_distribution[0])
        append(cmd, cap, " --random_distribution=%s", p->random_distribution);

    /* flush cadence — checkpoint / WAL dirtying.
     * fdatasync=N issues fdatasync() every N write ops; fsync=N likewise. */
    if (p->fdatasync > 0) append(cmd, cap, " --fdatasync=%d", p->fdatasync);
    if (p->fsync     > 0) append(cmd, cap, " --fsync=%d",     p->fsync);

    /* JSON+ gives clat_ns.percentile including p99/p999 */
    append(cmd, cap, " --output-format=json+ --output=%s", json_out);
}

/* ------------------------------------------------------------------ *
 * Test-file management
 * ------------------------------------------------------------------ */

static void test_file_for(const ClientConfig *c, char *out, size_t n) {
    snprintf(out, n, "test_file_%s_%s", c->name, c->file_size);
}

/* Pre-create a client's test file with fio --create_only if it is missing or
 * the wrong size. Doing this up front keeps the timed phases from paying file
 * layout cost and keeps refault accounting clean. */
static void ensure_test_file(const ClientConfig *c) {
    char file[MAX_STR];
    test_file_for(c, file, sizeof(file));
    if (access(file, F_OK) == 0) { VLOG("test file %s exists", file); return; }
    INFO("creating test file %s (%s)...", file, c->file_size);
    char cmd[MAX_CMD];
    snprintf(cmd, sizeof(cmd),
             "fio --name=create_%s --filename=%s --size=%s --rw=write --bs=1M "
             "--create_only=1 --ioengine=libaio --direct=1 > /dev/null 2>&1",
             c->name, file, c->file_size);
    if (system(cmd) != 0)
        INFO("warning: could not pre-create %s (fio installed?)", file);
}

/* Drop the page cache before a cached-mode phase so refaults are meaningful. */
static void drop_caches(void) {
    if (!is_linux()) return;
    FILE *f = fopen("/proc/sys/vm/drop_caches", "w");
    if (!f) { INFO("warning: drop_caches (need sudo?): %s", strerror(errno)); return; }
    fprintf(f, "3\n");
    fclose(f);
    VLOG("dropped page cache");
}

/* ------------------------------------------------------------------ *
 * Running a single client (all its phases) inside its cgroup
 * ------------------------------------------------------------------ */

/* Wrap the fio command so the spawned shell joins the cgroup before exec. */
static void wrap_with_cgroup(char *cmd, size_t cap, const char *cg_path) {
    if (!cg_path || !is_linux()) return;
    char buf[MAX_CMD];
    /* echo $$ is the shell pid, which gets written to cgroup.procs (moves process into the cgroup) */
    /* then, exec replaces what the shell is running from shell script with the fio command */
    snprintf(buf, sizeof(buf),
             "echo $$ > %s/cgroup.procs 2>/dev/null; exec %s", cg_path, cmd);
    snprintf(cmd, cap, "%s", buf);
}

/* Fork+exec a client's phase in the background; returns pid. */
static pid_t spawn_client_phase(const ClientConfig *c, const PhaseConfig *p,
                                const char *mode_str, bool cached,
                                const char *cg_path) {
    char test_file[MAX_STR], json_out[MAX_CMD], cmd[MAX_CMD];
    test_file_for(c, test_file, sizeof(test_file));

    char json_dir[MAX_CMD];
    snprintf(json_dir, sizeof(json_dir), "%s", opt.output_dir);
    ensure_dir(json_dir);
    snprintf(json_out, sizeof(json_out), "%s/%s_%s_p%d.json",
             opt.output_dir, c->name, mode_str, (int)(p - c->phases));

    /* build but don't execute the fio command (which performs the workload described by the PhaseConfig) */
    build_fio_cmd(cmd, sizeof(cmd), c, p, test_file, json_out, cached);
    /* build command to move the process into the cgroup and then execute the fio command */
    wrap_with_cgroup(cmd, sizeof(cmd), cg_path);
    VLOG("exec: %s", cmd);
    /* get the child process pid */
    pid_t pid = fork();
    if (pid == 0) {
        /* child: execute the fio command */
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    /* parent: return the child process pid */
    return pid;
}

/* ------------------------------------------------------------------ *
 * Run orchestration
 * ------------------------------------------------------------------ */

static const char *cgpath_or_null(const CgroupSet *set, const char *client, char *buf, size_t n) {
    if (!opt.use_cgroups || !set) return NULL;
    const CgroupConfig *g = cgroup_for_client(set, client);
    if (!g) return NULL;
    snprintf(buf, n, "%s/%s", CGROUP_ROOT, g->cgroup_name);
    return buf;
}

/* Run a set of clients concurrently for one cache mode, phase by phase. */
static void run_clients(Config *cfg, const CgroupSet *cgset,
                        const char **client_names, int n_clients,
                        bool cached) {
    const char *mode_str = cached ? "cached" : "direct";
    INFO("=== Running %d client(s) in %s mode ===", n_clients, mode_str);

    /* collect cgroup names (+ client labels) for the sampler / bpftrace */
    char cg_names[MAX_CGROUPS][MAX_STR];
    char bt_clients[MAX_CGROUPS][MAX_STR];
    int n_cg = 0;
    if (opt.use_cgroups && cgset) {
        for (int i = 0; i < n_clients && n_cg < MAX_CGROUPS; i++) {
            const CgroupConfig *g = cgroup_for_client(cgset, client_names[i]);
            if (!g) continue;
            snprintf(cg_names[n_cg], MAX_STR, "%s", g->cgroup_name);
            snprintf(bt_clients[n_cg], MAX_STR, "%s", client_names[i]);
            n_cg++;
        }
    }

    /* max phase count across clients */
    int max_phases = 1;
    for (int i = 0; i < n_clients; i++) {
        ClientConfig *c = find_client(cfg, client_names[i]);
        if (c && c->num_phases > max_phases) max_phases = c->num_phases;
    }

    /* pre-create every client's test file (fio --create_only) */
    for (int i = 0; i < n_clients; i++) {
        ClientConfig *c = find_client(cfg, client_names[i]);
        if (c) ensure_test_file(c);
    }

    pid_t sampler = start_sampler(mode_str, cg_names, n_cg);
    pid_t iostat  = start_iostat(mode_str);
    pid_t bpftrace_pid = start_bpftrace(mode_str, bt_clients, cg_names, n_cg);

    /* run-start absolute refault per client; cgroups were just recreated so this
     * is ~0. Used to report cumulative "total refaults per phase" (not just the
     * per-phase delta). */
    long base_refault[MAX_CLIENTS];
    for (int i = 0; i < n_clients; i++) {
        const CgroupConfig *g = cgset ? cgroup_for_client(cgset, client_names[i]) : NULL;
        base_refault[i] = g ? read_memstat_field(g->cgroup_name, "workingset_refault_file") : -1;
    }

    for (int ph = 0; ph < max_phases; ph++) {
        INFO("--- phase %d ---", ph);
        /* --drop-once: only clear the cache before phase 0 so B's reads can
         * accumulate across phases 1..N and evict A's pages by the later
         * phases, instead of every phase starting from a cold cache. */
        if (cached && (!opt.drop_once || ph == 0)) drop_caches();

        /* before-snapshot of memory.stat (refaults) to calculate workingset_refault_file_delta */
        /* refaults are a running total of page faults that have occurred per cgroup created */
        /* if we use /sys/fs/cgroup/clients/client1_steady across multiple benchmark runs, the counter keeps climbing */
        long prev_refault[MAX_CLIENTS];
        long prev_memcur[MAX_CLIENTS];
        long prev_pgfault[MAX_CLIENTS];
        long prev_pgmajfault[MAX_CLIENTS];
        long prev_rios[MAX_CLIENTS];
        long prev_file[MAX_CLIENTS];
        for (int i = 0; i < n_clients; i++) {
            prev_refault[i] = -1;
            prev_memcur[i] = -1;
            prev_pgfault[i] = -1;
            prev_pgmajfault[i] = -1;
            prev_rios[i] = -1;
            prev_file[i] = -1;
            const CgroupConfig *g = cgset ? cgroup_for_client(cgset, client_names[i]) : NULL;
            if (!g) continue;
            record_memstat(g->cgroup_name, client_names[i], mode_str, ph, "before",
                           -1, &prev_refault[i], -1, &prev_memcur[i], base_refault[i],
                           -1, &prev_pgfault[i], -1, &prev_pgmajfault[i],
                           -1, &prev_rios[i], -1, &prev_file[i]);
        }

        /* timed measurement: spawn all clients' phase-ph concurrently */
        pid_t pids[MAX_CLIENTS];
        for (int i = 0; i < n_clients; i++) {
            ClientConfig *c = find_client(cfg, client_names[i]);
            if (!c || ph >= c->num_phases || !c->phases[ph].present) { pids[i] = -1; continue; }
            char cgbuf[MAX_CMD];
            /* get the cgroup path for the client */
            const char *cg = cgpath_or_null(cgset, client_names[i], cgbuf, sizeof(cgbuf));
            /* fork+exec the client's phase in the background */
            /* returns the child process pid */
            pids[i] = spawn_client_phase(c, &c->phases[ph], mode_str, cached, cg);
        }

        /* wait for all clients' phases to complete as they run concurrently */
        for (int i = 0; i < n_clients; i++)
            if (pids[i] > 0) waitpid(pids[i], NULL, 0);
        // (void)npids;

        /* after-snapshot -> computes workingset_refault_file_delta / rios_delta /
         * file_bytes_delta */
        for (int i = 0; i < n_clients; i++) {
            const CgroupConfig *g = cgset ? cgroup_for_client(cgset, client_names[i]) : NULL;
            if (!g) continue;
            record_memstat(g->cgroup_name, client_names[i], mode_str, ph, "after",
                           prev_refault[i], NULL, prev_memcur[i], NULL, base_refault[i],
                           prev_pgfault[i], NULL, prev_pgmajfault[i], NULL,
                           prev_rios[i], NULL, prev_file[i], NULL);
        }
    }

    stop_iostat(iostat);
    stop_sampler(sampler);
    stop_bpftrace(bpftrace_pid);

    /* append a one-line-per-client run summary */
    char sumpath[MAX_CMD];
    snprintf(sumpath, sizeof(sumpath), "%s/summary.txt", opt.output_dir);
    FILE *sf = fopen(sumpath, "a");
    if (sf) {
        fprintf(sf, "[%s mode] clients:", mode_str);
        for (int i = 0; i < n_clients; i++) fprintf(sf, " %s", client_names[i]);
        fprintf(sf, "  phases=%d  cgroups=%s  psi=%s  bpftrace=%s\n",
                max_phases, opt.use_cgroups ? "on" : "off", opt.use_psi ? "on" : "off",
                bpftrace_pid > 0 ? "on" : "off");
        fclose(sf);
    }
    INFO("=== %s mode complete ===", mode_str);
}

static void run_for_modes(Config *cfg, const CgroupSet *cgset,
                          const char **names, int n) {
    if (opt.mode == MODE_BOTH || opt.mode == MODE_CACHED) run_clients(cfg, cgset, names, n, true);
    if (opt.mode == MODE_BOTH || opt.mode == MODE_DIRECT) run_clients(cfg, cgset, names, n, false);
}

/* ------------------------------------------------------------------ *
 * CLI
 * ------------------------------------------------------------------ */

static void usage(const char *argv0) {
    printf(
"Usage: %s [options] <workload | dual | all>\n"
"\n"
"Modes:\n"
"  <workload>   Run a single client section from the config (baseline/characterization)\n"
"  dual         Run client1_steady (A) + client2_noisy (B) concurrently (primary experiment)\n"
"  all          Run every client section defined in the config\n"
"\n"
"Options:\n"
"  -c, --config PATH        Workload config ini (default: fairness_configs.ini)\n"
"      --cgroup-config PATH  cgroup layout ini (enables cgroup setup)\n"
"      --no-cgroup          Disable cgroup setup (shared page-cache pool)\n"
"      --no-psi             Disable PSI (memory/io.pressure) sampling\n"
"      --no-bpftrace        Disable bpftrace memstall/iowait entry counts\n"
"                           (on by default; skipped if bpftrace/root/BTF missing).\n"
"      --bpftrace           Keep entry-count tracing on (default; accepted for\n"
"                           compatibility). Not a cache-miss metric.\n"
"      --drop-once          Cached mode: drop_caches before phase 0 only; cache\n"
"                           persists across later phases (default: drop every phase)\n"
"  -m, --mode MODE          cached | direct | both (default: both)\n"
"  -o, --output DIR         Results directory (default: benchmark_results)\n"
"  -v, --verbose            Verbose logging\n"
"  -h, --help               This help\n"
"\n"
"Notes:\n"
"  * Writer-B (Mechanism 2) pairings MUST run with -m cached; direct=1 disables\n"
"    dirty writeback and Mechanism 2 vanishes.\n"
"  * --drop-once is for multi-phase eviction stories: A's hot set is warmed\n"
"    once, then B's reads accumulate phase over phase and evict A from cache.\n"
"  * cgroups / PSI / memory.stat / /proc/vmstat require Linux (cgroup v2).\n"
"  * bpftrace entry counts are on by default; use --no-bpftrace to skip.\n"
"    The benchmark still runs if bpftrace is not installed.\n",
        argv0);
}

int main(int argc, char **argv) {
    const char *workload = NULL;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(argv[0]); return 0; }
        else if (!strcmp(a, "-v") || !strcmp(a, "--verbose")) opt.verbose = true;
        else if (!strcmp(a, "--no-cgroup")) opt.use_cgroups = false;
        else if (!strcmp(a, "--no-psi")) opt.use_psi = false;
        else if (!strcmp(a, "--no-bpftrace")) opt.use_bpftrace = false;
        else if (!strcmp(a, "--bpftrace")) opt.use_bpftrace = true;
        else if (!strcmp(a, "--drop-once")) opt.drop_once = true;
        else if ((!strcmp(a, "-c") || !strcmp(a, "--config")) && i + 1 < argc) opt.config_path = argv[++i];
        else if (!strcmp(a, "--cgroup-config") && i + 1 < argc) opt.cgroup_config_path = argv[++i];
        else if ((!strcmp(a, "-o") || !strcmp(a, "--output")) && i + 1 < argc) opt.output_dir = argv[++i];
        else if ((!strcmp(a, "-m") || !strcmp(a, "--mode")) && i + 1 < argc) {
            const char *m = argv[++i];
            if      (!strcmp(m, "cached")) opt.mode = MODE_CACHED;
            else if (!strcmp(m, "direct")) opt.mode = MODE_DIRECT;
            else if (!strcmp(m, "both"))   opt.mode = MODE_BOTH;
            else { INFO("error: bad mode '%s'", m); return 2; }
        }
        else if (a[0] == '-') { INFO("error: unknown option '%s'", a); usage(argv[0]); return 2; }
        else workload = a;
    }

    if (!workload) { usage(argv[0]); return 2; }

    Config cfg;
    if (!parse_config(opt.config_path, &cfg)) return 1;
    INFO("loaded %d client section(s) from %s", cfg.num_clients, opt.config_path);

    ensure_dir(opt.output_dir);

    CgroupSet cgset; bool have_cgset = false;
    if (opt.use_cgroups && opt.cgroup_config_path) {
        if (!parse_cgroup_config(opt.cgroup_config_path, &cgset)) return 1;
        if (!setup_cgroups(&cgset)) return 1;
        have_cgset = true;
    }
    const CgroupSet *cgptr = have_cgset ? &cgset : NULL;

    if (!strcmp(workload, "dual")) {
        const char *names[] = { "client1_steady", "client2_noisy" };
        for (int i = 0; i < 2; i++)
            if (!find_client(&cfg, names[i])) { INFO("error: dual needs section [%s]", names[i]); return 1; }
        run_for_modes(&cfg, cgptr, names, 2);
    } else if (!strcmp(workload, "all")) {
        const char *names[MAX_CLIENTS];
        for (int i = 0; i < cfg.num_clients; i++) names[i] = cfg.clients[i].name;
        for (int i = 0; i < cfg.num_clients; i++) {
            const char *one[] = { names[i] };
            run_for_modes(&cfg, cgptr, one, 1);
        }
    } else {
        if (!find_client(&cfg, workload)) { INFO("error: no section [%s] in config", workload); return 1; }
        const char *one[] = { workload };
        run_for_modes(&cfg, cgptr, one, 1);
    }

    INFO("done. results in %s/", opt.output_dir);
    return 0;
}
