# MiniKV 性能实验报告模板

状态：参数化 benchmark 已实现；正式 Linux 数据待在固定环境执行。本文件不预填不可复现结论。

## 环境

- 日期 / Git commit：
- OS / Kernel：
- CPU / 内存 / 磁盘：
- 编译器 / Release 配置：
- 数据目录文件系统：

## 工作负载矩阵

| read ratio | value | threads | cache | sync | ops/s | P50 | P95 | P99 | disk reads | hit rate | errors |
|---:|---:|---:|---|---|---:|---:|---:|---:|---:|---:|---:|
| 100 | 100B | 1 | off | never | | | | | | | |
| 80 | 1KB | 4 | on | never | | | | | | | |
| 50 | 4KB | 4 | off | never | | | | | | | |
| 0 | 1KB | 1 | off | always | | | | | | | |

## 恢复与 Compaction

| records/live keys | value | recovery ms | before bytes | after bytes | reclaimed | compact ms |
|---:|---:|---:|---:|---:|---:|---:|
| | | | | | | |

## 结论写法

只陈述同一环境下的可重复对比。例如：“开启 2K 容量 LRU 后 disk reads 下降 X%，对应吞吐变化 Y%；在 sync=always 下写吞吐下降 Z%，说明持久性策略是主要变量。”不要只挑最好数字，也不要把缓存命中延迟说成底层磁盘随机读性能。
