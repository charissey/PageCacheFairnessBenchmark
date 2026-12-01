# Page-Cache Fairness Benchmark

Measures **page-cache isolation failures** between co-located Linux tenants:
the **p99 read-latency spike** a latency-sensitive reader suffers when a noisy
neighbor shares the page cache.

Requires **Linux with cgroup v2** (and usually `sudo`). macOS is build-only.

- **Poster:** [Page-Cache Fairness Under Multi-Tenant Memory Contention](https://docs.google.com/presentation/d/1arQ_6M-1S_GMU1uC8SFhAfQ46Eg2nBBoc3mx7sdDDEs/edit?usp=sharing)
- **Full runbook:** [summary.md](summary.md) — CLI flags, Senpai setup, telemetry, troubleshooting
- **Authors:** Charisse Yeung, Soujanya Ponnapalli

## Purpose

Tenant A's p99 spike decomposes into two mechanisms:

```
A's p99 spike = (A's cache-miss rate) × (baseline_read + writeback_queue_delay(B))
                └─────── Mechanism 1 ───────┘   └────────── Mechanism 2 ──────────┘
```

- **Mechanism 1 — eviction only:** B runs a large *clean* sequential scan, fills
  the LRU, and evicts A's hot pages. A re-faults them from disk. No writeback.
- **Mechanism 2 — eviction + dirty writeback:** B runs *buffered writes*, so it
  both evicts A's pages **and** generates dirty pages whose flushes land in the
  I/O queue ahead of A's reads, inflating A's per-miss latency.

Default configs exercise **Mechanism 1** (clean scanner). Mechanism 2 is
supported by the harness — set `[client2_noisy]` to buffered `randwrite` and
compare A's p99 at the same eviction rate.

Workloads are organized around **victim + noisy-neighbor pairings**, not a
single-workload sweep.

## Project structure

```
PageCacheFairnessBenchmark/
├── fairness_configs.ini           # Two-tenant: client1_steady + client2_noisy
├── fairness_configs_multi.ini     # Three-tenant: two good + one noisy
├── cgroup_shared.ini              # Shared 2G pool (dual)
├── cgroup_shared_multi.ini        # Shared 2G pool (multi)
├── cgroup_isolated.ini            # Per-tenant caps (dual)
├── cgroup_isolated_multi.ini      # Per-tenant caps (multi)
├── check_cgroups.sh               # Pre-flight cgroup v2 validation
├── benchmark.c                    # Harness (fio + cgroups + telemetry)
├── Makefile
├── Dockerfile
├── benchmark_analysis.py          # Phase summary (p99, refaults, PSI, …)
├── report_latency_timeseries.py   # 1 Hz p99 vs memory.high
├── report_io_utilization.py       # 1 Hz p99 / io.stat / PSI / throughput
├── senpai.py                      # Fairness controller (--senpai)
├── senpai_high.py                 # Upstream Senpai (--senpai-high)
├── setup_test_files.sh            # Optional dense test-file helpers
├── summary.md                     # Operator runbook
└── README.md
```

Per-run output lands under `-o <dir>` (default `benchmark_results/`): fio JSON,
`memstat/`, `psi/`, `dirty/`, `timeseries/`, `clat/`, optional `senpai/`.

## Quick start

### Prerequisites

- `fio`, `gcc` (C11), `make`, `sysstat` (`iostat`)
- `bpftrace` (default memstall/iowait entry counts; or `--no-bpftrace`)
- ~33 GB free disk (512M victim + 32G aggressor)

```bash
# Ubuntu / Debian
sudo apt-get update
sudo apt-get install fio gcc make sysstat bpftrace

# Confirm cgroup v2
stat -fc %T /sys/fs/cgroup   # expect cgroup2fs
```

### Build and dual run (Mechanism 1)

```bash
git clone https://github.com/charissey/PageCacheFairnessBenchmark.git
cd PageCacheFairnessBenchmark
make

sudo ./check_cgroups.sh --cgroup-config cgroup_shared.ini
sudo ./benchmark -v --drop-once --cgroup-config cgroup_shared.ini \
  -m cached -o results/cached_dual dual

./benchmark_analysis.py results/cached_dual
./report_io_utilization.py results/cached_dual
./report_latency_timeseries.py results/cached_dual
```

`dual` runs `client1_steady` (512M rate-limited randread) with `client2_noisy`
(32G sequential read, quiet → burst → quiet) under a shared 2G pool.

### Three tenants (`multi`)

Two 256 MiB good tenants plus one 32 GiB noisy neighbor. Combined hot set is
still 512 MiB. `client3_noisy` reuses `test_file_client2_noisy_32G`.

```bash
sudo ./benchmark -v --drop-once \
  -c fairness_configs_multi.ini \
  --cgroup-config cgroup_shared_multi.ini \
  -m cached -o results/cached_multi multi
```

### Test files

The harness creates `test_file_<client>_<file_size>` on first use. Pre-creating
with `make setup-files` is optional and uses a different naming scheme.

> Always run writer-B pairings with `-m cached`. In `direct` mode fio bypasses
> the page cache and Mechanism 2 vanishes.

## Experiment cases

Hold tenants and runtime fixed; change **one** knob per step. Use `-o` per case.

| Case | Setup | What it isolates |
|------|--------|------------------|
| 1 | Each client alone | Standalone p99 / throughput |
| 2 | Concurrent + `cgroup_isolated.ini` | Whether separate cgroups keep p99 ≈ baseline |
| 3 | Concurrent + `cgroup_shared.ini` (2G) | Interference with nothing protecting A |
| 4 | Shared + cap only the victim | Whether limiting A helps or hurts |
| 5 | Shared + cap only the aggressor | Whether capping B bounds A's p99 |

```bash
# Case 1
sudo ./benchmark -v --drop-once --cgroup-config cgroup_isolated.ini \
  -m cached -o results/client1 client1_steady
sudo ./benchmark -v --drop-once --cgroup-config cgroup_isolated.ini \
  -m cached -o results/client2 client2_noisy

# Case 2
sudo ./benchmark -v --drop-once --cgroup-config cgroup_isolated.ini \
  -m cached -o results/cached_isolated dual

# Cases 3–5 — edit a single memory.max in cgroup_shared.ini
sudo ./benchmark -v --drop-once --cgroup-config cgroup_shared.ini \
  -m cached -o results/cached_dual dual
```

For Mechanism 2, set `[client2_noisy]` to `randwrite` (cached mode) and compare
A's p99 against a clean-read B at the same rate. Intensity sweeps and full
phase tables are in [summary.md](summary.md).

## What to look for

Primary signal: **Tenant A's p99** (and IOPS) across conditions.

- **A alone** → flat p99, near cache-hit latency after warm.
- **A + B (clean read)** → p99 / IOPS hurt in B's burst from eviction and device
  contention (Mechanism 1). Isolated cgroups largely avoid this.
- **A + B (buffered write)** → expect further p99 elevation at equal eviction
  (Mechanism 2); confirm with `nr_writeback` / `file_dirty`.
- **A + B under `memory.min` / `memory.low`** → partial recovery for reader B;
  residual elevation for writer B motivates cross-layer coordination.

`benchmark_analysis.py` also reports `workingset_refault_file_delta`,
`memory.current`, PSI stall duration, and per-phase cache / IO utilization.

### Key metrics

- **p99 / p999 read latency (µs)** — objective (fio `clat_ns`)
- **`workingset_refault_file_delta`** — eviction churn per phase
- **`target_file_resident_bytes`** — mincore residency of the tenant's own file
  (prefer over `memory.stat` `file`, which includes harness overhead)
- **PSI `some` (memory + io)** — stall duration
- **1 Hz timeseries** — align A's p99 with B's memory / IO / `memory.high`

## Senpai controllers

The harness records **1 Hz timeseries** by default and can start a controller
after phase 0 (warmup).

| Flag | Script | Behavior |
|------|--------|----------|
| `--senpai` | `senpai.py` | Dynamic victim / bursty roles; `memory.low` from refaults; demand-weighted `memory.high` |
| `--senpai-high` | `senpai_high.py` | Upstream [Senpai](https://github.com/facebookincubator/senpai): PSI → `memory.high` only |

```bash
# Fairness controller (dual)
sudo ./benchmark -v --drop-once --senpai \
  --cgroup-config cgroup_shared.ini \
  -m cached -o results/senpai dual

# Fairness controller (multi) — protects both good tenants
sudo ./benchmark -v --drop-once --senpai \
  -c fairness_configs_multi.ini \
  --cgroup-config cgroup_shared_multi.ini \
  -m cached -o results/senpai_multi multi

# Upstream Senpai baseline (high only)
sudo ./benchmark -v --drop-once --senpai-high \
  --cgroup-config cgroup_shared.ini \
  -m cached -o results/senpai_high dual
```

Related flags: `--senpai-script`, `--senpai-client`, `--senpai-victim`,
`--senpai-min-size`, `--senpai-max-size`, `--senpai-interval`,
`--senpai-pressure`, `--senpai-low-min`, `--senpai-low-max`. Disable recording
with `--no-timeseries` / `--no-clat-log`.

Full flag matrix, CSV layouts, and interpretation notes:
[summary.md — Senpai and 1 Hz timeseries](summary.md#14-senpai-and-1-hz-timeseries).

## Configuration

Edit `fairness_configs.ini` (or `fairness_configs_multi.ini`) per phase:

- `pattern`, `block_size`, `numjobs`, `iodepth`, `rate_iops`, `runtime`, `ioengine`
- `file_size` — choose **relative to `memory.max`**
- Optional: `io_size`, `random_distribution`, `fdatasync`, `fsync`

`dual` requires sections named `client1_steady` and `client2_noisy`.
`multi` runs every section in the config concurrently.

> **`rate_iops` is per fio job.** With `numjobs=4` and `rate_iops=73000`,
> aggregate issued IOPS can be up to ~292k (device permitting).

## Troubleshooting

| Symptom | Fix |
|---------|-----|
| cgroup / `drop_caches` warnings | Run with `sudo`; confirm cgroup v2 |
| Empty `psi/` | Kernel PSI off, or `--no-psi` |
| Empty `psi_entries/` | Install bpftrace, or pass `--no-bpftrace` |
| `PermissionError` writing report CSVs | `sudo chown -R $USER results/<dir>` |
| ENOSPC / empty fio JSON | `df -h .` — need room for the 32G aggressor |
| p99 looks like saturation, not SLO | Victim must be rate-limited (`rate_iops`) |

```bash
sudo ./check_cgroups.sh --cgroup-config cgroup_shared.ini
```

## License

Benchmark harness and analysis scripts are under the MIT License — see
[LICENSE](LICENSE).

`senpai_high.py` is an unmodified copy of
[facebookincubator/senpai](https://github.com/facebookincubator/senpai) and
remains under the **GNU GPL v2**. `senpai.py` is an original fairness
controller for this benchmark (MIT), not a derivative of that upstream file.
