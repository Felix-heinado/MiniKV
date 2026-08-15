# MiniKV 核心手写练习

这些练习不是重写整个仓库，而是确保面试时能独立写出关键模块。

## 必须独立写出

1. LRU：`list<pair<K,V>> + unordered_map<K, iterator>`，完成 get/put/erase，15～25 分钟。
2. 二进制 u32 小端编码与解码，说明为什么不能直接写 struct。
3. 固定头日志恢复伪代码：边界检查、长度、CRC、valid offset。
4. 线程安全 KV 内存版：shared_mutex，读共享、写独占。
5. TCP 行协议缓冲：从多次 recv 中提取以 `\n` 结尾的完整消息。

## 能补全骨架

1. `append_record(operation, key, value)`。
2. `read_value_at(offset, size)` 加校验。
3. Compaction 的“写临时文件—建立新索引—切换”流程。
4. 百分位延迟：排序后获取 P50/P95/P99。
5. 生产者—消费者：mutex、condition_variable、停止条件。

## 每题回答模板

- 数据结构/状态是什么？
- 时间与空间复杂度是什么？
- 哪些操作必须加锁？
- 失败或异常时状态是否仍一致？
- 如何写一个测试证明？

如果只能默写代码、不能回答这五问，说明还没有真正掌握。
