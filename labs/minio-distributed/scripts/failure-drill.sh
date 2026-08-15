#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/.."
trap 'rm -f drill-sample.txt' EXIT
printf 'MiniKV MinIO failure drill sample\n' > drill-sample.txt
docker compose ps
docker compose exec -T mc mc pipe lab/minikv-lab/drill-sample.txt < drill-sample.txt
docker compose stop minio4
docker compose exec -T mc mc cat lab/minikv-lab/drill-sample.txt
docker compose start minio4
docker compose exec -T mc mc admin heal --recursive lab
docker compose exec -T mc mc stat lab/minikv-lab/drill-sample.txt
