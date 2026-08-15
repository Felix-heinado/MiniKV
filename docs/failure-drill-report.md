# MinIO 故障演练记录

状态：待在可用的 Docker 环境中执行。仓库仅提供可复现配置与脚本，未预填实验结论。

## 环境

- 日期：
- 操作系统与 Docker 版本：
- CPU / 内存 / 磁盘：
- MinIO 镜像版本：

## 操作与证据

| 步骤 | 命令 | 预期 | 实际输出/截图 |
|---|---|---|---|
| 集群健康 | `docker compose ps` | 四节点 healthy | 待填写 |
| 写入对象 | 演练脚本 | 上传成功 | 待填写 |
| 停止节点 | `docker compose stop minio4` | 一节点停止 | 待填写 |
| 故障期间读取 | `mc cat` | 根据纠删码与当前故障范围验证 | 待填写 |
| 恢复节点 | `docker compose start minio4` | 节点重新加入 | 待填写 |
| Healing | `mc admin heal --recursive lab` | 查看修复结果 | 待填写 |

## 结论

完成后只写实际观察到的现象，并解释本实验与生产环境的差异：单机 Docker Compose 不能证明跨机网络、真实磁盘故障或生产级稳定性。
