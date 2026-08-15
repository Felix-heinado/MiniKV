# MiniKV 代码阅读指南

目标不是记住每行，而是对每个模块回答：输入是什么、状态在哪里、失败会怎样、测试如何证明。

## 第 1 条线：磁盘记录

1. `include/minikv/log_format.h`：认识 Header 和 RecordLocation。
2. `src/log_format.cpp`：看小端编码、CRC 输入和格式校验。
3. 手画一条 Put：17 字节头、key、value，并计算 value offset。

必须能解释：为什么不直接把 C++ struct 写入磁盘？因为 padding、字节序和 ABI 不稳定。

## 第 2 条线：Put/Get/Delete

1. `include/minikv/kv_store.h`：先看公开 API、Options、Stats、Entry。
2. `src/kv_store.cpp` 的 `put -> append_record`。
3. `get -> read_value_at`。
4. `erase -> tombstone`。

必须能解释：索引为什么保存 offset；日志和索引更新顺序；Delete 为什么写记录。

## 第 3 条线：启动与压缩

1. `open -> handle_compaction_artifact -> recover`。
2. 跟踪 `valid_bytes` 如何移动。
3. 看 `compact` 如何创建新日志和新索引，再切换文件。

必须能解释：哪几种损坏会停止恢复；Compaction 后为什么所有 offset 都要重算。

## 第 4 条线：缓存与并发

1. `lru_cache.h`：哈希表保存链表迭代器。
2. `cached_kv_store.h`：cache-aside、一致性和统计。
3. 找出 KVStore 的 shared/unique lock 范围。

必须能解释：缓存命中为什么不增加 disk_reads；当前锁粒度为什么仍有瓶颈。

## 第 5 条线：网络

在 `src/server.cpp` 按 `socket -> bind -> listen -> epoll_wait -> accept/recv -> execute -> send` 阅读。重点看每连接缓冲如何处理半包/粘包，以及部分发送循环。

## 第 6 条线：证据

1. `tests/kv_store_tests.cpp`：把每个测试对应到一种风险。
2. `benchmark/benchmark.cpp`：找到参数解析、并发工作负载、分位数和三种场景。
3. `.github/workflows/ci.yml`：看 GCC/Clang、Sanitizer、Docker 和 Compose 校验。

验收标准：关闭文档后，能在 10 分钟内沿着 Put、Get、Recovery、Compaction 四条路径指出关键函数，并说出至少一个失败分支和对应测试。
