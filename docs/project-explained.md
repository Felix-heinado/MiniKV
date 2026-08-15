# MiniKV 项目完整讲解

## 一句话介绍

MiniKV 是我基于 C++17/Linux 实现的单机持久化 KV 引擎：写操作追加到带 CRC32 的二进制日志，内存哈希索引只保存 value 的磁盘 offset，支持重启恢复、损坏尾部截断、Compaction、LRU、并发访问和 epoll TCP 服务，并用参数化压测验证读写、恢复和压缩表现。

## 为什么做这个项目

我希望把哈希索引、文件 I/O、并发控制、数据持久化、异常恢复和性能验证放进一条真实可运行的数据链路，而不是分别停留在知识点层面。Bitcask 风格的追加日志结构清晰，既能覆盖存储后台的关键问题，又能把每个模块的输入、输出、失败路径和取舍说明白。

它比普通 CRUD 更接近存储引擎内部；同时我没有直接伪造分布式 KV，而是把分布式对象存储部分做成独立 MinIO 运行实验，明确区分“自研能力”和“部署运维实践”。

## 整体流程

### Put

1. 获取独占锁并校验 key/value 长度。
2. 编码 `magic + op + length + CRC + key + value`。
3. 先把完整记录追加到日志并 flush；Always 策略在 Linux 调用 `fsync`。
4. 日志成功后，把 `value_offset/value_size/checksum` 写入内存索引。
5. CachedKVStore 再更新 LRU。

先日志后索引，避免日志失败时内存暴露无法重启恢复的新值。

### Get

1. 先查 LRU，命中直接返回并调整最近使用顺序。
2. 未命中时通过哈希索引找到 offset、size 和 checksum。
3. 从日志指定位置读取 value，重新计算 CRC；不一致则拒绝返回损坏值。
4. 成功后回填 LRU。

哈希查找平均 O(1)，但 cache miss 仍有磁盘 I/O，不能把它描述成纯内存 O(1) 读取。

### Delete

先追加 Delete tombstone，再删除索引和缓存。如果只删除内存状态，重启回放旧 Put 时数据会复活。

### Recovery

从日志头顺序扫描，依次校验 magic、操作类型、长度、文件剩余空间和 CRC。Put 更新 offset 索引，Delete 删除 key。发现不完整或损坏记录时，截断到最后一个有效边界。

### Compaction

遍历当前有效索引，通过 offset 读出最新 value，写入临时日志并建立一份新索引；完整写完后用 backup/temporary 进行文件切换。启动时会处理残留 backup 或 compact 文件。当前实现用独占锁保证简单正确，因此压缩期间暂停写入。

### TCP

Linux 服务端使用非阻塞 socket 和 epoll 监听多个连接。每个连接维护自己的输入缓冲区，按换行符解决 TCP 半包/粘包；命令执行仍同步，因此不能仅凭 epoll 宣称完整高性能网络框架。

## 为什么选择这些技术

- C++17：有 RAII、`filesystem`、`optional`、`shared_mutex`，同时保留系统调用和资源管理能力。
- 追加日志：顺序写、状态恢复逻辑清楚；代价是旧版本占空间，需要 Compaction。
- offset 索引：不让所有 value 常驻内存；代价是 cache miss 需要文件读取。
- CRC32：低成本发现随机损坏和半写；不提供防篡改安全性。
- `shared_mutex`：读可并行、写互斥，正确性清晰；高写并发会有全局锁竞争。
- LRU：哈希表负责 O(1) 定位，双向链表负责 O(1) 调整和淘汰。
- epoll：单线程可监听多个连接的就绪事件；耗时存储操作仍可能阻塞事件循环。
- CMake/Docker/CI：让构建、测试、Sanitizer 和 Linux 容器验证可重复。

## 项目难点

### 1. 可信恢复边界

恢复不能“能读多少算多少”。必须在每一条记录进入索引前完成所有校验，并用 `valid_bytes` 保存最后可信边界，否则损坏数据可能污染状态。

### 2. offset 索引与数据一致性

覆盖写后索引必须指向最后一条 Put；Delete 后不能读取旧 offset；Compaction 后所有 offset 都会改变，因此需要边写新日志边构建新索引，切换成功后再整体替换。

### 3. Compaction 文件切换

不能原地覆盖有效日志。当前方案先产生完整临时文件，再经过 backup 切换；启动恢复还要区分主日志、backup 和 compact 文件的组合，避免中断后丢失唯一有效副本。

### 4. 缓存不是数据真相

Put 必须底层成功后再更新缓存，Delete 必须失效缓存，cache miss 才允许访问磁盘。通过 `disk_reads`、hits、misses 和 evictions 验证缓存确实减少 I/O，而不是只实现一个数据结构。

### 5. 性能数字要可解释

吞吐和尾延迟会受 read ratio、线程、value、cache、fsync、机器和数据规模影响。因此 benchmark 参数化并同时输出 errors、P50/P95/P99、disk reads、cache hit rate、log bytes；恢复和 Compaction 单独测量。

## 三分钟回答参考

我实现了一个 C++17/Linux 单机持久化 KV 引擎。写入采用 Bitcask 风格追加日志，每条二进制记录包含长度和 CRC32；内存哈希索引只保存 value 的 offset、大小和校验值，所以 value 不需要全量常驻内存。Get 先查 LRU，未命中再按 offset 读取磁盘并校验 CRC。启动时顺序回放日志重建索引，遇到半条记录或 CRC 错误会截断到最后有效位置。系统还支持 Delete tombstone、Compaction、`shared_mutex` 并发访问，以及 Linux 非阻塞 socket 和 epoll TCP 服务。难点主要是覆盖写、删除、压缩后 offset 的一致性，以及 Compaction 中断时文件切换恢复。我用 14 项自动测试和参数化 benchmark 验证正确性、缓存效果、读写延迟、恢复耗时和空间回收。项目仍是单机引擎；分布式对象存储部分我单独用 MinIO 四节点实验学习故障和 Healing，不把它说成自研分布式系统。

## 当前限制与下一步

如果继续工程化，我会先用长期打开的 fd 和 `pread` 减少每次 Get 打开文件的开销，再做 segment rotation/hint file 加快恢复，然后用 group commit 平衡 fsync 吞吐与持久性，最后根据 profiling 决定是否使用分片锁和后台 Compaction。每一步都先以基准和故障测试证明收益。
