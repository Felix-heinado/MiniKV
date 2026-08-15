# MiniKV

MiniKV 是基于 C++17/Linux 实现的单机持久化 KV 引擎。它采用 Bitcask 风格追加日志，将哈希索引、文件 I/O、并发控制、崩溃恢复、缓存和性能验证放在同一条可运行的数据链路中。

项目不宣称替代 RocksDB，也不把部署 MinIO 包装成自研分布式存储。自研 MiniKV 负责证明单机 KV、读写性能和稳定性能力；`labs/minio-distributed` 独立用于分布式对象存储运行与故障演练。

## 已实现能力

- Put / Get / Delete、覆盖写和 Delete tombstone。
- 二进制追加日志：magic、操作类型、长度字段和 CRC32。
- `key -> {value_offset, value_size, checksum}` 内存索引，value 不全量常驻内存。
- 启动回放、非法/不完整/CRC 错误尾部截断、在线读取 CRC 校验。
- `shared_mutex` 并发读写、哈希表加双向链表实现 LRU cache-aside；复合锁避免存储与缓存并发失配。
- Compaction、安全临时文件替换和中断残留恢复。
- Linux 非阻塞 Socket、epoll、PUT/GET/DEL/STATS/COMPACT 行协议。
- 参数化 benchmark：读写比、线程数、value 大小、cache、fsync、恢复与压缩。
- GCC、Clang、ASan/UBSan、Docker 非 root、TCP 和健康检查 CI。
- 独立 MinIO 四节点 Compose 配置、单节点停止/恢复/Healing 演练脚本。

## 架构

```text
CLI / TCP client
        |
Linux epoll server ---- PUT / GET / DEL / STATS / COMPACT
        |
CachedKVStore ---- LRU cache + hit/miss/eviction metrics
        |
KVStore ---- shared_mutex ---- key -> offset/size/checksum
        |
append-only minikv.log ---- CRC32 ---- recovery / truncation / compaction
```

写路径先追加并刷新日志，成功后才更新 offset 索引和缓存。读路径先查 LRU；未命中时通过 offset 读取 value，再校验 CRC 并回填缓存。启动时顺序回放日志，只有完整且校验正确的记录才进入索引。

磁盘记录格式：

```text
| magic 4B | op 1B | key_size 4B | value_size 4B | crc32 4B | key | value |
```

## 构建与测试

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

当前自动测试共 14 项，覆盖 CRUD、覆盖写、重启恢复、offset 读取、不完整尾部、CRC 损坏、在线损坏检测、参数边界、Compaction 及重启、Compaction 残留文件恢复、并发读写、LRU 和缓存一致性。

## 使用

```bash
./build/minikv_cli ./data
PUT name zhangziheng
GET name
DEL name
STATS
COMPACT
```

Linux TCP 服务：

```bash
./build/minikv_server 7379 ./data
printf 'PUT name zhangziheng\nGET name\n' | nc 127.0.0.1 7379
```

## 性能实验

```bash
# 80% 读、20% 写，4 线程，1KB value，开启缓存
./build/minikv_benchmark --operations=100000 --keys=10000 --threads=4 \
  --read-ratio=80 --value-size=1024 --cache=on --cache-capacity=2048

# 恢复耗时
./build/minikv_benchmark --scenario=recovery --keys=10000 --value-size=1024

# Compaction 前后空间和耗时
./build/minikv_benchmark --scenario=compaction --operations=100000 \
  --keys=10000 --value-size=1024
```

参数还支持 `--sync=never|always`、`--cache=on|off`。正式数据必须记录机器、系统、编译模式、数据量与参数；不得把 Windows 本机结果冒充 Linux 服务器结论。报告模板见 [`docs/performance-report.md`](docs/performance-report.md)。

## MinIO 对象存储实验

进入 [`labs/minio-distributed`](labs/minio-distributed)，复制 `.env.example` 为 `.env` 后运行 `docker compose up -d`。演练会停止一个节点、验证对象读取、恢复节点并触发 Healing。只有实际运行并保存证据后，才可在简历中写具体实验结果。

## 推荐阅读顺序

1. [`docs/project-explained.md`](docs/project-explained.md)：为什么做、整体流程、技术选型和难点。
2. [`docs/code-reading-guide.md`](docs/code-reading-guide.md)：按数据流阅读源码。
3. [`docs/from-scratch-exercises.md`](docs/from-scratch-exercises.md)：核心模块手写练习。
4. [`docs/interview-qa.md`](docs/interview-qa.md)：项目追问参考回答。
5. [`docs/one-week-learning-plan.md`](docs/one-week-learning-plan.md)：45 小时总准备计划。
6. [`docs/distributed-storage-basics.md`](docs/distributed-storage-basics.md)：分布式与对象存储边界。

## 明确边界

- 单日志文件，尚未实现 segment rotation 和 hint file。
- 全局读写锁易于保证正确性，但高写并发下会竞争。
- 每次读 miss 会打开文件并读取，生产实现可用长期 fd、`pread` 与 I/O 调度优化。
- Compaction 当前暂停写入，没有后台合并与双写切换。
- TCP 行协议没有认证、TLS、限流和完整背压。
- 没有自研 Raft、多副本、分片、S3 协议或分布式一致性。

这些边界是后续优化方向，不应被包装成已完成能力。
