# MiniKV

基于 C++17/Linux 实现的单机持久化 KV 存储引擎。项目采用 Bitcask 风格设计：写操作顺序追加到日志，内存哈希索引保存每个 key 的最新值，启动时扫描日志恢复状态。

它不是分布式数据库，也不宣称替代 RocksDB。项目重点实现存储引擎从 API、磁盘格式、崩溃恢复、并发控制到性能验证的完整主链路。

第一次阅读建议从 [`docs/project-explained.md`](docs/project-explained.md) 开始，其中完整回答了为什么做、整体流程、技术选型、项目难点和面试介绍方式。代码注释只解释关键设计原因，避免用逐行翻译代码的无效注释制造噪声。

## 技术能力

- **KV Engine**：Put/Get/Delete、内存索引、追加日志、重启恢复、Compaction。
- **C++ 与数据结构**：`unordered_map`、双向链表、RAII、智能资源管理、异常处理。
- **多线程**：`shared_mutex` 实现并发读、互斥写；LRU 自身使用互斥锁保护。
- **Linux 系统能力**：文件 I/O、可配置 `fsync`、TCP Socket、非阻塞 I/O、`epoll`。
- **稳定性**：CRC32、尾部不完整记录截断、重启恢复、ASan/UBSan、自动化测试。
- **性能分析**：基准程序输出吞吐量与 P50/P95/P99 延迟，所有数字由实际运行产生。

没有实现或虚构 Hadoop、S3、Lustre、GPFS、GlusterFS、Raft、多副本和分布式一致性。

## 核心架构

```text
CLI / TCP client
        |
        v
Linux epoll server ---- line protocol: PUT / GET / DEL / STATS / COMPACT
        |
        v
CachedKVStore ---- LRU cache (hash table + doubly linked list)
        |
        v
KVStore ---- shared_mutex ---- unordered_map<string, value>
        |
        v
append-only minikv.log ---- CRC32 ---- recovery / truncation / compaction
```

### 写路径

1. 获取写锁。
2. 校验 key/value 长度。
3. 将记录编码为二进制格式并追加到日志。
4. 刷新输出流；`SyncPolicy::Always` 时额外执行 Linux `fsync`。
5. 更新内存索引与 LRU 缓存。

### 读路径

1. 先查 LRU；命中时将节点移动到链表头部。
2. 未命中则获取 KVStore 读锁，从内存哈希索引查询。
3. 查询成功后回填 LRU。

当前版本把 value 保存在内存中，使读取路径保持平均 O(1)。这一设计简化了第一版的数据访问路径，但数据容量受内存限制；下一阶段可以把索引改为 `key -> (file_id, offset, size)`，再通过 `pread` 读取磁盘 value。

### 磁盘记录格式

```text
| magic 4B | op 1B | key_size 4B | value_size 4B | crc32 4B | key | value |
```

CRC 的输入是 `op + key + value`。恢复时遇到非法 magic、非法长度、不完整尾部或 CRC 不匹配，就停止扫描并截断到最后一个完整记录。

## 构建

要求 Linux、C++17 编译器与 CMake 3.16+。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## 使用

### CLI

```bash
./build/minikv_cli ./data
PUT name zhangziheng
GET name
DEL name
STATS
COMPACT
```

### Linux TCP 服务

```bash
./build/minikv_server 7379 ./data
printf 'PUT name zhangziheng\nGET name\n' | nc 127.0.0.1 7379
```

协议按行解析，支持：

- `PUT key value`
- `GET key`
- `DEL key`
- `STATS`
- `COMPACT`

## 测试

当前自动测试共 9 项，覆盖：

1. Put/Get/Delete 与覆盖写。
2. 重启日志回放及删除标记恢复。
3. 不完整日志尾部识别和截断。
4. CRC 损坏识别和安全截断。
5. 空 key、超长 key/value 与未打开状态校验。
6. Compaction 缩小日志及压缩后重启恢复。
7. 多线程并发读写。
8. LRU 淘汰顺序。
9. 缓存删除失效。

CI 使用 GCC、Clang、ASan/UBSan，并执行 Docker TCP 协议冒烟测试与容器健康检查；运行阶段使用非 root 用户。

## 性能基准

```bash
./build/minikv_benchmark 100000
```

输出示例字段：

```text
sequential_put ops=... ops_per_sec=... p50_us=... p95_us=... p99_us=...
random_get    ops=... ops_per_sec=... p50_us=... p95_us=... p99_us=...
```

不要把不同机器的结果直接比较。正式报告需要记录 CPU、内存、磁盘、编译模式、数据量、value 大小和同步策略。

本地 Windows/MSVC Release、10,000 次操作的首次验证结果（仅作为功能与基准工具验证，不冒充 Linux CI 数据）：

```text
sequential_put ops_per_sec=113200.29 p50_us=8.30 p95_us=10.60 p99_us=18.90
random_get    ops_per_sec=5221114.19 p50_us=0.20 p95_us=0.30 p99_us=0.50
```

## 设计取舍

- **为什么追加写？** 顺序写路径简单，避免原地随机修改；代价是旧记录需要 Compaction 清理。
- **为什么内存索引？** Get 可做到平均 O(1)；代价是 key 数量受内存容量限制。
- **为什么 shared_mutex？** 读操作可以并发，写操作保持互斥；实现容易解释，适合作为第一版。
- **为什么只截断尾部？** 追加日志中，正常崩溃最常见的是末条记录未写完整；中间损坏需要更复杂的跳过和修复策略。
- **为什么 LRU 单独封装？** 存储正确性不依赖缓存，缓存出错时可绕过，模块边界清晰。

## 项目边界与下一步

适合下一阶段实现：

- 索引保存磁盘 offset，value 不常驻内存。
- 文件轮转和 hint 文件，加快启动恢复。
- 批量写和 group commit。
- 更完整的写缓冲、背压与连接限流。
- ThreadSanitizer、故障注入和更系统的压测报告。

在没有完成副本一致性、故障恢复和网络分区验证前，不将 Raft、多副本或简单的多进程包装计入项目能力。

## 参考

- Basho/Riak Bitcask 设计论文。
- GitHub 上的 Atendb、alphaDB、bitcask、litecask 等开源实现用于理解设计思路。

项目代码应独立实现；参考仓库的许可证和实现不能被删除、冒充或直接改名提交。
