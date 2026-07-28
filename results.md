# Page-Cache Fairness Analysis — results/client1 - Client1 only

## 📈 READ LATENCY (Tenant A objective)
==================================================
  client1_steady_cached_p0.json [client1_steady_p0]: avg=0.9us p50=0.8us p99=1.3us p999=20.4us iops=49999 bw=195.3MiB/s
  
  client1_steady_cached_p1.json [client1_steady_p1]: avg=0.9us p50=0.8us p99=1.1us p999=25.5us iops=49999 bw=195.3MiB/s
  
  client1_steady_cached_p2.json [client1_steady_p2]: avg=0.9us p50=0.8us p99=2.2us p999=25.0us iops=49999 bw=195.3MiB/s

## 🔁 WORKING SET REFAULTS (page-cache eviction churn)
==================================================

**client1_steady_cached:**
  phase 0: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
  
  phase 1: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
  
  phase 2: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)

## 💾 MEMORY CONSUMPTION (cgroup memory.current + page faults)
==================================================

**client1_steady_cached:**
  phase 0 (before):       0.0 MiB
  
  phase 0 (after):     537.7 MiB  |  pgfault_delta=4,556  pgmajfault_delta=205
  
  phase 1 (before):     537.7 MiB
  
  phase 1 (after):     538.1 MiB  |  pgfault_delta=3,667  pgmajfault_delta=0
  
  phase 2 (before):     538.1 MiB
  
  phase 2 (after):     538.4 MiB  |  pgfault_delta=3,669  pgmajfault_delta=0

## 🎯 CACHE HIT / MISS (fio logical reads vs. device reads)
==================================================
  Approximate: miss ≈ device reads seen in iostat during the phase
  window; hit = fio's logical reads minus that. iostat samples are
  bucketed by report index, not exact timestamp — treat as an
  estimate, not an exact count.

**client1_steady_cached:**
  phase 0: logical_reads=3,000,001  hit=2,997,305 (99.91%)  miss≈2,696 (0.09%)
  
  phase 1: logical_reads=3,000,001  hit=2,999,983 (100.00%)  miss≈18 (0.00%)
  
  phase 2: logical_reads=3,000,001  hit=2,999,652 (99.99%)  miss≈349 (0.01%)

## 💧 DIRTY-PAGE PRESSURE (vmstat + per-cgroup file_dirty)
==================================================
  client1_steady_cached_dirty: file_dirty peak=300,326,912  file_writeback peak=100,663,296
  
  vmstat_cached: nr_dirty peak=73,768  nr_writeback peak=24,576  pgpgin peak=902,783  pgscan_kswapd peak=0

## 🚦 PSI PRESSURE (memory + io 'some' stall over run)
==================================================
  client1_steady_cached: memory=0.0ms  io=1598.3ms

# Page-Cache Fairness Analysis — results/cached_isolated - Isolated cgroup
## 📈 READ LATENCY (Tenant A objective)
==================================================
  client1_steady_cached_p0.json [client1_steady_p0]: avg=0.9us p50=0.8us p99=1.1us p999=20.9us iops=49999 bw=195.3MiB/s
  
  client1_steady_cached_p1.json [client1_steady_p1]: avg=1.0us p50=0.9us p99=1.8us p999=24.7us iops=49999 bw=195.3MiB/s
  
  client1_steady_cached_p2.json [client1_steady_p2]: avg=0.8us p50=0.8us p99=1.0us p999=22.4us iops=49999 bw=195.3MiB/s
  
  client2_noisy_cached_p0.json [client2_noisy_p0]: avg=5.7us p50=6.9us p99=8.4us p999=21.4us iops=1024 bw=4.0MiB/s
  
  client2_noisy_cached_p1.json [client2_noisy_p1]: avg=105.1us p50=43.3us p99=1036.3us p999=1646.6us iops=535919 bw=2093.4MiB/s
  
  client2_noisy_cached_p2.json [client2_noisy_p2]: avg=6.0us p50=6.9us p99=7.6us p999=17.8us iops=1024 bw=4.0MiB/s

## 🔁 WORKING SET REFAULTS (page-cache eviction churn)
==================================================
**client1_steady_cached:**
  phase 0: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
  
  phase 1: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
  
  phase 2: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
**client2_noisy_cached:**
  phase 0: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
  
  phase 1: delta          352 pages (     1.4 MiB)  |  total          352 pages (     1.4 MiB)
  
  phase 2: delta       62,104 pages (   242.6 MiB)  |  total       62,456 pages (   244.0 MiB)

## 💾 MEMORY CONSUMPTION (cgroup memory.current + page faults)
==================================================
**client1_steady_cached:**
  phase 0 (before):       0.0 MiB
  
  phase 0 (after):     529.2 MiB  |  pgfault_delta=3,761  pgmajfault_delta=175
  
  phase 1 (before):     529.2 MiB
  
  phase 1 (after):     532.0 MiB  |  pgfault_delta=3,709  
  pgmajfault_delta=47
  
  phase 2 (before):     532.0 MiB
  
  phase 2 (after):     535.4 MiB  |  pgfault_delta=3,690  pgmajfault_delta=71
**client2_noisy_cached:**
  phase 0 (before):       0.0 MiB
  
  phase 0 (after):     252.3 MiB  |  pgfault_delta=3,731  pgmajfault_delta=148
  
  phase 1 (before):     252.3 MiB
  
  phase 1 (after):    2041.3 MiB  |  pgfault_delta=6,463  pgmajfault_delta=329
  
  phase 2 (before):    2041.3 MiB
  
  phase 2 (after):    2038.2 MiB  |  pgfault_delta=3,671  pgmajfault_delta=55
## 🎯 CACHE HIT / MISS (fio logical reads vs. device reads)
==================================================
  Approximate: miss ≈ device reads seen in iostat during the phase
  window; hit = fio's logical reads minus that. iostat samples are
  bucketed by report index, not exact timestamp — treat as an
  estimate, not an exact count.
**client1_steady_cached:**
  phase 0: logical_reads=3,000,001  hit=2,995,966 (99.87%)  miss≈4,035 (0.13%)
  
  phase 1: logical_reads=3,000,000  hit=2,883,618 (96.12%)  miss≈116,382 (3.88%)
  
  phase 2: logical_reads=3,000,001  hit=2,993,478 (99.78%)  miss≈6,523 (0.22%)
**client2_noisy_cached:**
  phase 0: logical_reads=61,440  hit=57,405 (93.43%)  miss≈4,035 (6.57%)
  
  phase 1: logical_reads=32,156,239  hit=32,039,857 (99.64%)  miss≈116,382 (0.36%)
  
  phase 2: logical_reads=61,440  hit=54,917 (89.38%)  miss≈6,523 (10.62%)

## 💧 DIRTY-PAGE PRESSURE (vmstat + per-cgroup file_dirty)
==================================================
  client1_steady_cached_dirty: file_dirty peak=20,480  file_writeback peak=0

  client2_noisy_cached_dirty: file_dirty peak=32,768  file_writeback peak=0
  vmstat_cached: nr_dirty peak=129  nr_writeback peak=42  pgpgin peak=35,857,807  pgscan_kswapd peak=0

## 🚦 PSI PRESSURE (memory + io 'some' stall over run)
==================================================
  client1_steady_cached: memory=0.0ms  io=88.4ms

  client2_noisy_cached: memory=706.1ms  io=30101.8ms


# Page-Cache Fairness Analysis — results/cached_dual - Shared cgroup

## 📈 READ LATENCY (Tenant A objective)
==================================================
  client1_steady_cached_p0.json [client1_steady_p0]: avg=0.9us p50=0.8us p99=1.3us p999=22.4us iops=50000 bw=195.3MiB/s
  
  client1_steady_cached_p1.json [client1_steady_p1]: avg=945.9us p50=1.0us p99=5406.7us p999=6455.3us iops=6800 bw=26.6MiB/s
  
  client1_steady_cached_p2.json [client1_steady_p2]: avg=977.5us p50=872.4us p99=7372.8us p999=13697.0us iops=7179 bw=28.0MiB/s
  
  client2_noisy_cached_p0.json [client2_noisy_p0]: avg=5.8us p50=6.8us p99=7.5us p999=21.9us iops=1024 bw=4.0MiB/s
  
  client2_noisy_cached_p1.json [client2_noisy_p1]: avg=113.3us p50=45.3us p99=1122.3us p999=1695.7us iops=497053 bw=1941.6MiB/s
  
  client2_noisy_cached_p2.json [client2_noisy_p2]: avg=5.5us p50=6.8us p99=10.7us p999=24.2us iops=1024 bw=4.0MiB/s

## 🔁 WORKING SET REFAULTS (page-cache eviction churn)
==================================================

**client1_steady_cached:**
  phase 0: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
  
  phase 1: delta       99,344 pages (   388.1 MiB)  |  total       99,344 pages (   388.1 MiB)
  
  phase 2: delta      298,122 pages (  1164.5 MiB)  |  total      397,466 pages (  1552.6 MiB)

**client2_noisy_cached:**
  phase 0: delta            0 pages (     0.0 MiB)  |  total            0 pages (     0.0 MiB)
  
  phase 1: delta          295 pages (     1.2 MiB)  |  total          295 pages (     1.2 MiB)
  
  phase 2: delta       61,564 pages (   240.5 MiB)  |  total       61,859 pages (   241.6 MiB)

## 💾 MEMORY CONSUMPTION (cgroup memory.current + page faults)
==================================================

**client1_steady_cached:**
  phase 0 (before):       0.0 MiB
  
  phase 0 (after):     528.0 MiB  |  pgfault_delta=3,763  pgmajfault_delta=174
  
  phase 1 (before):     528.0 MiB
  
  phase 1 (after):      18.1 MiB  |  pgfault_delta=4,575  pgmajfault_delta=367
  
  phase 2 (before):      18.1 MiB
  
  phase 2 (after):     255.3 MiB  |  pgfault_delta=3,736  pgmajfault_delta=93

**client2_noisy_cached:**
  phase 0 (before):       0.0 MiB
  
  phase 0 (after):     253.2 MiB  |  pgfault_delta=3,748  pgmajfault_delta=152
  
  phase 1 (before):     253.2 MiB
  
  phase 1 (after):    2022.5 MiB  |  pgfault_delta=6,437  pgmajfault_delta=350
  
  phase 2 (before):    2022.5 MiB
  
  phase 2 (after):    1774.2 MiB  |  pgfault_delta=3,709  pgmajfault_delta=80

## 🎯 CACHE HIT / MISS (fio logical reads vs. device reads)
==================================================
  Approximate: miss ≈ device reads seen in iostat during the phase
  window; hit = fio's logical reads minus that. iostat samples are
  bucketed by report index, not exact timestamp — treat as an
  estimate, not an exact count.

**client1_steady_cached:**
  phase 0: logical_reads=3,000,001  hit=2,995,822 (99.86%)  miss≈4,179 (0.14%)
  
  phase 1: logical_reads=408,016  hit=127,462 (31.24%)  miss≈280,554 (68.76%)
  
  phase 2: logical_reads=430,761  hit=64,627 (15.00%)  miss≈366,134 (85.00%)

**client2_noisy_cached:**
  phase 0: logical_reads=61,440  hit=57,261 (93.20%)  miss≈4,179 (6.80%)

  phase 1: logical_reads=29,824,169  hit=29,543,615 (99.06%)  miss≈280,554 (0.94%)

  phase 2: logical_reads=61,440  hit=0 (0.00%)  miss≈61,440 (100.00%)

## 💧 DIRTY-PAGE PRESSURE (vmstat + per-cgroup file_dirty)
==================================================
  clients_client1_steady_cached_dirty: file_dirty peak=28,672  file_writeback peak=0

  clients_client2_noisy_cached_dirty: file_dirty peak=32,768  file_writeback peak=0

  vmstat_cached: nr_dirty peak=123  nr_writeback peak=14  pgpgin peak=53,617,411  pgscan_kswapd peak=0

## 🚦 PSI PRESSURE (memory + io 'some' stall over run)
==================================================
  clients_client1_steady_cached: memory=2725.6ms  io=67141.7ms

  clients_client2_noisy_cached: memory=811.0ms  io=28020.7ms