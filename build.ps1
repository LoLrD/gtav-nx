param(
    [Parameter(Position = 0)][string]$Game,
    [Parameter(Position = 1)][string]$Result
)

$Root = $PSScriptRoot
$Image = 'gtav-nx-build'
$Work = 'gtav-nx-work'
$Checker = 'python:3.12-alpine'

function Stop-Build([string[]]$Lines) {
    Write-Host ''
    $Lines | ForEach-Object { Write-Host $_ -ForegroundColor Red }
    exit 1
}

function Get-Drive([string]$Path) {
    [IO.Path]::GetPathRoot($Path)
}

if (-not $Game) {
    Write-Host @'
Builds GTA V for the Switch from your own game files.

  powershell -ExecutionPolicy Bypass -File build.ps1 "D:\your game files" ["E:\folder for the result"]

The first folder holds your two disc images and Title Update 27, or the game already unpacked
(docs/building-gtav.md, "Your game files"). Without a second folder the result goes to out\ here.
If the build stops, run the same command again: it goes on from where it was.
'@
    exit 2
}

$Game = $Game.Trim('"')
if (-not (Test-Path -LiteralPath $Game -PathType Container)) {
    Stop-Build "There is no such folder: $Game", 'Write the whole path in quotes, for example "D:\GTA V".'
}
$Game = (Get-Item -LiteralPath $Game).FullName
if (-not $Result) { $Result = Join-Path $Root 'out' }
$Result = [IO.Directory]::CreateDirectory($Result.Trim('"')).FullName

if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
    Stop-Build 'Docker is not installed. Install Docker Desktop, start it and run this command again:',
        '  https://docs.docker.com/desktop/setup/install/windows-install/'
}
$system = docker version -f '{{.Server.Os}}' 2>$null
if ($LASTEXITCODE -ne 0) {
    Stop-Build 'Docker is installed but not running. Start Docker Desktop, wait until it says that it is running,',
        'and run this command again.'
}
if ($system -ne 'linux') {
    Stop-Build 'Docker is set to Windows containers. Right-click its icon near the clock, choose',
        '"Switch to Linux containers..." and run this command again.'
}

if (docker ps -q --filter "name=^$Image$") {
    Write-Host 'A build is already running, here it is:'
    docker attach $Image
    exit $LASTEXITCODE
}

$dockerDrive = Get-Drive ([Environment]::GetFolderPath('LocalApplicationData'))
$dockerFree = ([IO.DriveInfo]$dockerDrive).AvailableFreeSpace
$same = [int]((Get-Drive $Result) -eq $dockerDrive)
docker image inspect $Image 2>$null | Out-Null
$ready = [int]($LASTEXITCODE -eq 0)

Write-Host 'Checking your game files and the free space...'
docker image inspect $Checker 2>$null | Out-Null
if ($LASTEXITCODE -ne 0) {
    docker pull -q $Checker | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Stop-Build 'Could not download from Docker Hub. Check your internet connection and run the same command again.'
    }
}
$folders = '--mount', "type=bind,source=$Root,target=/src,readonly", '--mount', "type=bind,source=$Game,target=/data,readonly",
    '--mount', "type=bind,source=$Result,target=/out", '--mount', "type=volume,source=$Work,target=/gtav-nx"
docker run --rm @folders -e PYTHONDONTWRITEBYTECODE=1 -e "DOCKER_FREE=$dockerFree" -e "SAME_DISK=$same" -e "IMAGE_READY=$ready" `
    $Checker python3 /src/tools/docker/game_folder.py check /data /gtav-nx /out
if ($LASTEXITCODE -eq 125) {
    Stop-Build 'Docker could not open one of the folders:', "  $Root", "  $Game", "  $Result",
        'Put them on a disk of this computer, not on a network drive.'
}
if ($LASTEXITCODE -ne 0) { exit 1 }

if (-not $ready) { Write-Host 'Preparing the build tools. This happens once and takes 5 to 40 minutes.' }
$arch = docker version -f '{{.Server.Arch}}'
docker build -t $Image --build-arg "TARGETARCH=$arch" (Join-Path $Root 'tools/docker')
if ($LASTEXITCODE -ne 0) {
    Stop-Build 'Could not prepare the build tools. Check your internet connection and run the same command again:',
        'it goes on from where it stopped.'
}

Write-Host 'Building. The first time takes 1 to 3 hours. To stop, press Ctrl+C: the same command goes on later.'
$window = @()
if (-not [Console]::IsInputRedirected -and -not [Console]::IsOutputRedirected) { $window = @('-it') }
$logs = Join-Path $Result 'logs'
docker run --rm --init --name $Image @window @folders -e JOBS -e "LOGS_NAME=$logs" `
    --entrypoint bash $Image /src/tools/docker/build.sh sd
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$card = Join-Path (Join-Path $Result 'sd') 'switch'
Write-Host ''
Write-Host 'Ready. Copy this folder to the root of your SD card:'
Write-Host "  $card"
Write-Host 'Then start the game from the Homebrew Menu (docs/building-gtav.md, "Install").'
