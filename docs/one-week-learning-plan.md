# MiniKV 一周学习与面试准备

目标不是背诵代码，而是每天完成“原理说明 + 画图 + 运行验证 + 常见追问”四件事。

## 第 1 天：KV 与 Bitcask 主线

- 会解释 key/value、内存索引、追加日志、覆盖写、删除标记。
- 手画 Put/Get/Delete 流程。
- 阅读 `kv_store.h` 和 `append_record()`。
- 能回答：为什么不用原地更新文件？

## 第 2 天：二进制格式与恢复

- 理解 magic、operation、长度字段、CRC32。
- 跟踪 `recover()` 如何重建索引。
- 人工在日志末尾追加垃圾，观察重启截断。
- 能回答：如何区分完整记录和半条记录？

## 第 3 天：并发与 Linux 持久化

- 理解 `shared_lock`、`unique_lock`、读多写少场景。
- 理解 `flush` 与 `fsync` 的区别。
- 运行并发测试。
- 能回答：锁的粒度是什么？当前实现的性能瓶颈在哪里？

## 第 4 天：Compaction 与 LRU

- 理解旧值为什么占空间，以及 Compaction 如何只保留最新值。
- 用“哈希表 + 双向链表”手写 LRU 操作图。
- 能回答：LRU 的 Get/Put 为什么是 O(1)？

## 第 5 天：TCP、非阻塞 I/O 与 epoll

- 理解 socket、bind、listen、accept、recv、send。
- 理解阻塞与非阻塞的区别。
- 画出一个 epoll 线程管理多个连接的流程。
- 能回答：当前服务为什么仍不是完整高并发生产系统？

## 第 6 天：测试、Sanitizer 与压测

- 逐个解释 9 项测试覆盖的风险：CRUD、恢复、异常尾部、CRC 损坏、参数边界、Compaction、并发、LRU 和缓存一致性。
- 理解 ASan/UBSan 分别检查什么。
- 理解吞吐量、P50/P95/P99。
- 记录机器配置和真实基准结果。

## 第 7 天：项目复盘与岗位映射

- 用 3 分钟完整介绍项目。
- 用 10 分钟讲读写、恢复、并发、Compaction、LRU。
- 准备“当前限制”和“下一步优化”，避免夸大。
- 将 CI 实际通过结果和真实基准数字写入简历。

## 每天的验收标准

每天结束前都完成以下四项，做不到就不要急着进入下一天：

1. 不看文档手画当天模块的数据流或结构图。
2. 指着源代码说出核心函数的输入、输出、锁和异常路径。
3. 亲手运行至少一个能证明功能的测试，并解释测试为什么有效。
4. 用自己的话回答当天追问，不能只背术语。

## 一周内必须会讲，暂时不用深挖

必须会讲：`unordered_map`、追加日志、二进制记录、CRC32、日志回放、`shared_mutex`、Compaction、LRU、非阻塞 Socket、epoll、吞吐量和分位延迟。

知道边界即可：页缓存、`fsync`、Reactor、Sanitizer、Docker 和 CI。

本周不作为简历能力声称：Raft、多副本、分片重平衡、Hadoop、S3 协议、Lustre / GPFS / GlusterFS 内部实现。

## 代码阅读顺序

1. `include/minikv/kv_store.h`：先看公开 API、配置和统计字段。
2. `src/kv_store.cpp`：依次看 `put/get/erase`、`append_record`、`recover`、`compact`。
3. `include/minikv/lru_cache.h`：对照链表头尾理解访问与淘汰。
4. `include/minikv/cached_kv_store.h`：理解缓存只是存储层外的包装。
5. `src/server.cpp`：从 `socket -> bind -> listen -> epoll_wait -> recv -> execute` 顺序阅读。
6. `tests/kv_store_tests.cpp`：把每项测试对应到一种故障风险。
7. `benchmark/benchmark.cpp`：理解计时、排序、吞吐量和百分位的计算。

## 三分钟介绍模板

MiniKV 是我为了学习 C++/Linux 存储后台而实现的单机持久化 KV 引擎。它采用 Bitcask 风格设计，写操作顺序追加到日志，内存哈希索引保存每个 key 的最新值，因此读操作平均复杂度为 O(1)。日志记录包含长度和 CRC，启动时逐条扫描恢复；如果最后一条记录因异常退出写入不完整，系统会截断到最后一个有效位置。并发控制使用 shared_mutex，读操作可并发、写操作互斥；同时实现 Compaction 清理旧记录，以及哈希表加双向链表的 LRU 缓存。Linux 服务端使用非阻塞 socket 和 epoll，项目通过自动测试、Sanitizer、Docker 和基准程序验证正确性、稳定性与性能。
