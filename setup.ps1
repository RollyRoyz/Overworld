$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot
if (-not (Test-Path -LiteralPath '.env')) {
    $settings = @(
        "DB_PASSWORD=$([guid]::NewGuid().ToString('N'))"
        "ADMIN_KEY=$([guid]::NewGuid().ToString('N'))"
        "FRIEND_KEY=$([guid]::NewGuid().ToString('N'))"
        'IDLE_SECONDS=0'
    )
    $settings | Out-File -FilePath '.env' -Encoding ascii -NoClobber
}
foreach ($folder in 'servers', 'backups') {
    New-Item -Path $folder -ItemType Directory -Force | Out-Null
}
docker compose up --build --detach
if ($LASTEXITCODE -ne 0) { throw 'Docker Compose failed' }
Write-Host 'Open http://127.0.0.1:8080 and use ADMIN_KEY from .env.'
