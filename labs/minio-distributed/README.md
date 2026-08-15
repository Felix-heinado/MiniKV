# MinIO 四节点分布式对象存储实验

这是与自研 MiniKV 分开的运行实践。它用于理解对象、Bucket、纠删码、节点故障、恢复与 Healing，不把 MinIO 能力包装成自研分布式系统。

## 启动

1. 复制 `.env.example` 为 `.env`，修改本地密码。
2. 执行 `docker compose up -d`。
3. 执行 `docker compose ps`，确认四个 MinIO 节点健康。
4. 浏览器访问 `http://localhost:9001`，API 地址是 `http://localhost:9000`。

## 故障演练

运行 `scripts/failure-drill.ps1` 或 `scripts/failure-drill.sh`。脚本只操作当前 Compose 项目：写入样例对象、停止 `minio4`、验证对象仍可读、恢复节点、触发 Healing 并查看对象元数据。

请把实际命令、输出、机器配置和日期记录到 `docs/failure-drill-report.md`。没有实际运行前，不应在简历中写具体可用性或性能结论。

## 清理

- 保留数据：`docker compose down`
- 删除本实验的四个数据卷：`docker compose down -v`

第二条会删除实验数据，只在明确不再需要时执行。
