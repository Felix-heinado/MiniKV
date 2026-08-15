$ErrorActionPreference = 'Stop'

$projectDirectory = Split-Path -Parent $PSScriptRoot
Push-Location $projectDirectory
try {
    docker compose ps
    Set-Content -LiteralPath '.\drill-sample.txt' -Value 'MiniKV MinIO failure drill sample'
    Get-Content -Raw -LiteralPath '.\drill-sample.txt' |
        docker compose exec -T mc mc pipe lab/minikv-lab/drill-sample.txt
    docker compose stop minio4
    docker compose exec -T mc mc cat lab/minikv-lab/drill-sample.txt
    docker compose start minio4
    docker compose exec -T mc mc admin heal --recursive lab
    docker compose exec -T mc mc stat lab/minikv-lab/drill-sample.txt
}
finally {
    Remove-Item -LiteralPath '.\drill-sample.txt' -ErrorAction SilentlyContinue
    Pop-Location
}
