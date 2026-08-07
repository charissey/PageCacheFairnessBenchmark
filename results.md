# Page-Cache Fairness Analysis — results/client1 - Client1 only

## 📈 READ LATENCY (Tenant A objective)

client1_steady_cached_p0.json [client1_steady_p0]: avg=48.5us p50=0.8us p99=987.1us p999=1036.3us iops=50000 bw=195.3MiB/s
client1_steady_cached_p1.json [client1_steady_p1]: avg=0.8us p50=0.8us p99=1.5us p999=22.7us iops=49999 bw=195.3MiB/s
client1_steady_cached_p2.json [client1_steady_p2]: avg=0.8us p50=0.8us p99=1.1us p999=24.2us iops=49999 bw=195.3MiB/s
## 🔁 WORKING SET REFAULTS (page-cache eviction churn)

**client1_steady_cached:**
phase 0: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
phase 1: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
phase 2: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
## 💾 MEMORY CONSUMPTION (cgroup memory.current + page faults)

**client1_steady_cached:**
phase 0 (before):       0.0 MiB
phase 0 (after):     539.3 MiB  |  pgfault_delta=3,746  pgmajfault_delta=205
phase 1 (before):     539.3 MiB
phase 1 (after):     539.4 MiB  |  pgfault_delta=3,648  pgmajfault_delta=0
phase 2 (before):     539.4 MiB
phase 2 (after):     539.9 MiB  |  pgfault_delta=3,668  pgmajfault_delta=0
## 🎯 CACHE HIT / MISS (fio logical reads vs. device reads)

Approximate: miss ≈ device reads seen in iostat during the phase
window; hit = fio's logical reads minus that. iostat samples are
bucketed by report index, not exact timestamp — treat as an
estimate, not an exact count.
**client1_steady_cached:**
phase 0: logical_reads=3,000,001  hit=2,868,280 (95.61%)  miss≈131,721 (4.39%)
phase 1: logical_reads=3,000,001  hit=2,999,977 (100.00%)  miss≈24 (0.00%)
phase 2: logical_reads=3,000,001  hit=3,000,001 (100.00%)  miss≈0 (0.00%)
## 💧 DIRTY-PAGE PRESSURE (vmstat + per-cgroup file_dirty)

client1_steady_cached_dirty: file_dirty peak=20,480  file_writeback peak=0
vmstat_cached: nr_dirty peak=64  nr_writeback peak=7  pgpgin peak=72,398,727  pgscan_kswapd peak=0
## 🚦 PSI PRESSURE (memory + io 'some' stall over run)

client1_steady_cached: memory=0.0ms  io=12124.1ms


# Page-Cache Fairness Analysis — results/cached_isolated - Isolated cgroup
## 📈 READ LATENCY (Tenant A objective)

client1_steady_cached_p0.json [client1_steady_p0]: avg=49.3us p50=0.8us p99=962.6us p999=1056.8us iops=49999 bw=195.3MiB/s
client1_steady_cached_p1.json [client1_steady_p1]: avg=1.0us p50=0.9us p99=1.8us p999=23.7us iops=49999 bw=195.3MiB/s
client1_steady_cached_p2.json [client1_steady_p2]: avg=0.8us p50=0.8us p99=1.1us p999=24.2us iops=49999 bw=195.3MiB/s
client2_noisy_cached_p0.json [client2_noisy_p0]: avg=5.7us p50=6.6us p99=12.6us p999=22.1us iops=1024 bw=4.0MiB/s
client2_noisy_cached_p1.json [client2_noisy_p1]: avg=106.6us p50=43.3us p99=1036.3us p999=1630.2us iops=528174 bw=2063.2MiB/s
client2_noisy_cached_p2.json [client2_noisy_p2]: avg=5.4us p50=6.6us p99=7.8us p999=17.8us iops=1024 bw=4.0MiB/s
## 🔁 WORKING SET REFAULTS (page-cache eviction churn)

**client1_steady_cached:**
phase 0: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
phase 1: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
phase 2: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
**client2_noisy_cached:**
phase 0: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
phase 1: delta          382 pages (     1.5 MiB)  |  total          382 pages (     1.5 MiB)
phase 2: delta            0 pages (     0.0 MiB)  |  total          382 pages (     1.5 MiB)
## 💾 MEMORY CONSUMPTION (cgroup memory.current + page faults)

**client1_steady_cached:**
phase 0 (before):       0.0 MiB
phase 0 (after):     526.0 MiB  |  pgfault_delta=3,772  pgmajfault_delta=166
phase 1 (before):     526.0 MiB
phase 1 (after):     530.2 MiB  |  pgfault_delta=3,710  pgmajfault_delta=58
phase 2 (before):     530.2 MiB
phase 2 (after):     533.0 MiB  |  pgfault_delta=3,698  pgmajfault_delta=71
**client2_noisy_cached:**
phase 0 (before):       0.0 MiB
phase 0 (after):     254.3 MiB  |  pgfault_delta=3,742  pgmajfault_delta=164
phase 1 (before):     254.3 MiB
phase 1 (after):    1017.9 MiB  |  pgfault_delta=6,486  pgmajfault_delta=321
phase 2 (before):    1017.9 MiB
phase 2 (after):    1014.7 MiB  |  pgfault_delta=3,671  pgmajfault_delta=74
## 🎯 CACHE HIT / MISS (fio logical reads vs. device reads)

Approximate: miss ≈ device reads seen in iostat during the phase
window; hit = fio's logical reads minus that. iostat samples are
bucketed by report index, not exact timestamp — treat as an
estimate, not an exact count.
**client1_steady_cached:**
phase 0: logical_reads=3,000,001  hit=2,866,896 (95.56%)  miss≈133,105 (4.44%)
phase 1: logical_reads=3,000,001  hit=2,877,887 (95.93%)  miss≈122,114 (4.07%)
phase 2: logical_reads=3,000,001  hit=2,994,174 (99.81%)  miss≈5,827 (0.19%)
**client2_noisy_cached:**
phase 0: logical_reads=61,440  hit=0 (0.00%)  miss≈61,440 (100.00%)
phase 1: logical_reads=31,692,037  hit=31,569,923 (99.61%)  miss≈122,114 (0.39%)
phase 2: logical_reads=61,440  hit=55,613 (90.52%)  miss≈5,827 (9.48%)
## 💧 DIRTY-PAGE PRESSURE (vmstat + per-cgroup file_dirty)

client1_steady_cached_dirty: file_dirty peak=24,576  file_writeback peak=0
client2_noisy_cached_dirty: file_dirty peak=32,768  file_writeback peak=0
vmstat_cached: nr_dirty peak=138  nr_writeback peak=8  pgpgin peak=89,645,091  pgscan_kswapd peak=0
## 🚦 PSI PRESSURE (memory + io 'some' stall over run)

client1_steady_cached: memory=0.0ms  io=12048.7ms
client2_noisy_cached: memory=761.0ms  io=29955.1ms


# Page-Cache Fairness Analysis — results/cached_dual - Shared cgroup

## 📈 READ LATENCY (Tenant A objective)

client1_steady_cached_p0.json [client1_steady_p0]: avg=48.8us p50=0.8us p99=954.4us p999=1056.8us iops=49999 bw=195.3MiB/s
client1_steady_cached_p1.json [client1_steady_p1]: avg=832.9us p50=0.9us p99=5406.7us p999=6520.8us iops=7607 bw=29.7MiB/s
client1_steady_cached_p2.json [client1_steady_p2]: avg=105.3us p50=19.6us p99=1003.5us p999=1531.9us iops=49999 bw=195.3MiB/s
client1_steady_cached_p3.json [client1_steady_p3]: avg=0.8us p50=0.8us p99=1.0us p999=24.2us iops=49999 bw=195.3MiB/s
client2_noisy_cached_p0.json [client2_noisy_p0]: avg=5.5us p50=6.6us p99=15.9us p999=21.9us iops=1024 bw=4.0MiB/s
client2_noisy_cached_p1.json [client2_noisy_p1]: avg=116.9us p50=45.8us p99=1171.5us p999=1761.3us iops=472875 bw=1847.2MiB/s
client2_noisy_cached_p2.json [client2_noisy_p2]: avg=5.9us p50=6.7us p99=8.4us p999=22.7us iops=1024 bw=4.0MiB/s
client2_noisy_cached_p3.json [client2_noisy_p3]: avg=5.7us p50=6.6us p99=7.0us p999=17.8us iops=1024 bw=4.0MiB/s
## 🔁 WORKING SET REFAULTS (page-cache eviction churn)

**client1_steady_cached:**
phase 0: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
phase 1: delta       25,637 pages (   100.1 MiB)  |  total       25,637 pages (   100.1 MiB)
phase 2: delta      239,054 pages (   933.8 MiB)  |  total      264,691 pages (  1033.9 MiB)
phase 3: delta          196 pages (     0.8 MiB)  |  total      264,887 pages (  1034.7 MiB)
**client2_noisy_cached:**
phase 0: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
phase 1: delta          135 pages (     0.5 MiB)  |  total          135 pages (     0.5 MiB)
phase 2: delta          522 pages (     2.0 MiB)  |  total          657 pages (     2.6 MiB)
phase 3: delta            0 pages (     0.0 MiB)  |  total          657 pages (     2.6 MiB)
## 💾 MEMORY CONSUMPTION (cgroup memory.current + page faults)

**client1_steady_cached:**
phase 0 (before):       0.0 MiB
phase 0 (after):     526.7 MiB  |  pgfault_delta=3,761  pgmajfault_delta=163
phase 1 (before):     526.7 MiB
phase 1 (after):      28.3 MiB  |  pgfault_delta=4,623  pgmajfault_delta=339
phase 2 (before):      28.3 MiB
phase 2 (after):     528.2 MiB  |  pgfault_delta=3,727  pgmajfault_delta=82
phase 3 (before):     528.2 MiB
phase 3 (after):     529.5 MiB  |  pgfault_delta=3,650  pgmajfault_delta=28
**client2_noisy_cached:**
phase 0 (before):       0.0 MiB
phase 0 (after):     253.2 MiB  |  pgfault_delta=3,730  pgmajfault_delta=164
phase 1 (before):     253.2 MiB
phase 1 (after):    2012.1 MiB  |  pgfault_delta=6,474  pgmajfault_delta=342
phase 2 (before):    2012.1 MiB
phase 2 (after):    1501.3 MiB  |  pgfault_delta=3,700  pgmajfault_delta=62
phase 3 (before):    1501.3 MiB
phase 3 (after):    1495.5 MiB  |  pgfault_delta=3,618  pgmajfault_delta=24
## 🎯 CACHE HIT / MISS (fio logical reads vs. device reads)

Approximate: miss ≈ device reads seen in iostat during the phase
window; hit = fio's logical reads minus that. iostat samples are
bucketed by report index, not exact timestamp — treat as an
estimate, not an exact count.
**client1_steady_cached:**
phase 0: logical_reads=3,000,001  hit=2,867,061 (95.57%)  miss≈132,940 (4.43%)
phase 1: logical_reads=456,410  hit=186,483 (40.86%)  miss≈269,927 (59.14%)
phase 2: logical_reads=3,000,001  hit=2,706,181 (90.21%)  miss≈293,820 (9.79%)
phase 3: logical_reads=3,000,001  hit=2,999,899 (100.00%)  miss≈102 (0.00%)
**client2_noisy_cached:**
phase 0: logical_reads=61,440  hit=0 (0.00%)  miss≈61,440 (100.00%)
phase 1: logical_reads=28,373,896  hit=28,103,969 (99.05%)  miss≈269,927 (0.95%)
phase 2: logical_reads=61,440  hit=0 (0.00%)  miss≈61,440 (100.00%)
phase 3: logical_reads=61,440  hit=61,338 (99.83%)  miss≈102 (0.17%)
## 💧 DIRTY-PAGE PRESSURE (vmstat + per-cgroup file_dirty)

clients_client1_steady_cached_dirty: file_dirty peak=28,672  file_writeback peak=0
clients_client2_noisy_cached_dirty: file_dirty peak=32,768  file_writeback peak=0
vmstat_cached: nr_dirty peak=112  nr_writeback peak=0  pgpgin peak=489,434,787  pgscan_kswapd peak=0
## 🚦 PSI PRESSURE (memory + io 'some' stall over run)

clients_client1_steady_cached: memory=7175.1ms  io=75822.6ms

clients_client2_noisy_cached: memory=855.3ms  io=27907.9ms
