# BSCopy build and test on Windows, through WSL2 (Ubuntu 24.04).
#
#   .\build.ps1 setup    one time: create the WSL distro "BSCopy-Build" and
#                        install the build packages (about 1.5 GB)
#   .\build.ps1 test     app tests: build the app, copy tests, UI screenshots
#                        -> output\host-test
#   .\build.ps1 image    build the SD card image (45-120 min the first time)
#                        -> output\rpi3b\deploy
#   .\build.ps1 qemu     boot the built image in QEMU (emulated Pi, no display)
#   .\build.ps1 all      test + image + qemu: everything CI checks before a release
#   .\build.ps1 shell    open a Linux shell in the build copy
#   .\build.ps1 clean    remove the build copy's output (keeps the downloads)
#
# Options: -Distro <name> (default BSCopy-Build), -Jobs <n> (parallel jobs),
#          -Location <folder> (setup: where the distro's disk goes; default:
#          WSL's own folder on C:, or <this drive>\WSL\<distro> if C: is short
#          of space; an image build needs about 25 GB)
#
# The build runs on WSL's Linux file system, in ~/BSCopy of the user "bscopy":
# Buildroot cannot build on a Windows drive. Each command first copies this
# folder there (no git commit needed), applies the executable bits that git
# records, and refuses files with Windows (CRLF) line endings in the parts that
# run on Linux. Results are copied back into output\ here.
#
# If Windows blocks the script, run .\build.cmd <command> (bypasses the policy)

param(
	[Parameter(Position = 0)]
	[ValidateSet('setup', 'test', 'image', 'qemu', 'all', 'shell', 'clean', 'help')]
	[string]$Command = 'help',
	[string]$Distro = 'BSCopy-Build',
	[int]$Jobs = 0,
	[string]$Location = ''
)

$ErrorActionPreference = 'Stop'
$env:WSL_UTF8 = '1'
$Root = $PSScriptRoot
$User = 'bscopy'
$Board = 'rpi3b'

# Buildroot host requirements (same list as the Dockerfile), plus the app
# tests and the QEMU boot test
$Packages = 'bash bc binutils build-essential bzip2 ca-certificates cpio curl file ' +
	'g++ gcc git gzip libncurses-dev make patch perl python3 rsync sed ' +
	'tar unzip wget xz-utils zip cmake ccache ' +
	'pkg-config libfreetype-dev fonts-dejavu-core netpbm ' +
	'qemu-system-arm qemu-utils mtools fdisk'

function Write-Step([string]$Text) { Write-Host "==> $Text" -ForegroundColor Green }

function Test-Distro {
	# Windows PowerShell 5.1 turns a native command's stderr into an error
	$ErrorActionPreference = 'Continue'
	$list = & wsl.exe --list --quiet 2>$null
	if ($LASTEXITCODE -ne 0 -or $null -eq $list) { return $false }
	foreach ($name in $list) {
		if (($name -replace "`0", '').Trim() -eq $Distro) { return $true }
	}
	return $false
}

# Runs a bash script in the distro. The script travels base64-encoded, so no
# quoting is lost between PowerShell, wsl.exe and bash, and runs from a file,
# so a command that reads standard input cannot swallow the rest of it.
function Invoke-Wsl([string]$Script, [string]$As = $User) {
	# Buildroot refuses a PATH with spaces, and WSL appends the Windows PATH
	$full = "set -euo pipefail`n" +
		"export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin LANG=C.UTF-8 LC_ALL=C.UTF-8`n" +
		$Script
	$bytes = [Text.Encoding]::UTF8.GetBytes(($full -replace "`r", ''))
	$b64 = [Convert]::ToBase64String($bytes)
	# --exec: start bash directly; without it wsl.exe passes the command
	# through the login shell, which expands $(...) and $f too early
	& wsl.exe -d $Distro -u $As --exec bash -c "f=`$(mktemp); echo $b64 | base64 -d > `$f; bash `$f; rc=`$?; rm -f `$f; exit `$rc"
	if ($LASTEXITCODE -ne 0) { throw "failed in WSL (exit code $LASTEXITCODE)" }
}

function Assert-Ready {
	if (-not (Test-Distro)) { throw "WSL distro '$Distro' not found: run .\build.ps1 setup first" }
}

# bash: copy this folder to ~/BSCopy and check it ($SRC = this folder in WSL)
$WinRoot = $Root -replace '\\', '/'
$Sync = @"
SRC=`$(wslpath -a '$WinRoot')
W=`$HOME/BSCopy
mkdir -p "`$W"
echo "==> copying `$SRC to `$W"
rsync -a --delete --chmod=D755,F644 \
	--exclude=/output/ --exclude=/.cache/ --exclude=/.git/ \
	--exclude='/src/bscopy/*.o' --exclude=/src/bscopy/bscopy \
	"`$SRC/" "`$W/"
# Windows does not keep executable bits: apply the ones git records
git -c safe.directory='*' -C "`$SRC" ls-files -s |
	awk '`$1 == "100755" { sub(/^[^\t]*\t/, ""); print }' |
	while IFS= read -r f; do if [ -f "`$W/`$f" ]; then chmod +x "`$W/`$f"; fi; done
# scripts and configs with Windows line endings break on Linux
crlf=`$(cd "`$W" && grep -rlI `$'\r' build.sh Dockerfile br2-external tests src .github 2>/dev/null || true)
if [ -n "`$crlf" ]; then
	echo "ERROR: these files have Windows (CRLF) line endings:" >&2
	echo "`$crlf" | sed 's/^/  /' >&2
	exit 1
fi
cd "`$W"
"@

function Invoke-Setup {
	if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) {
		throw 'WSL is not installed: run "wsl --install" in an administrator PowerShell, restart, then run this again'
	}
	if (-not (Test-Distro)) {
		$sysFree = (Get-PSDrive ($env:SystemDrive.TrimEnd(':'))).Free / 1GB
		if (-not $Location -and $sysFree -lt 30) {
			# WSL cannot start (Catastrophic failure) when its disk cannot grow
			$Location = Join-Path ((Split-Path -Qualifier $Root) + '\') "WSL\$Distro"
			Write-Step ("{0} has only {1:N1} GB free: putting the distro in {2}" -f $env:SystemDrive, $sysFree, $Location)
		}
		$where = @()
		if ($Location) {
			New-Item -ItemType Directory -Force $Location | Out-Null
			$free = (Get-PSDrive ((Split-Path -Qualifier $Location).TrimEnd(':'))).Free / 1GB
			if ($free -lt 25) { Write-Warning ("{0:N1} GB free in {1}: an image build needs about 25 GB" -f $free, $Location) }
			$where = @('--location', $Location)
		}
		Write-Step "Installing Ubuntu 24.04 in WSL as '$Distro' (one time)"
		& wsl.exe --install -d Ubuntu-24.04 --name $Distro --no-launch @where
		if ($LASTEXITCODE -ne 0) { throw 'WSL could not install Ubuntu 24.04' }
		if (-not (Test-Distro)) { throw "WSL did not register '$Distro'" }
	}
	Write-Step "Installing the build packages in '$Distro'"
	Invoke-Wsl -As root @"
export DEBIAN_FRONTEND=noninteractive
apt-get update -q
apt-get install -y -q --no-install-recommends $Packages
# Buildroot and some of its packages refuse to build as root
id -u $User >/dev/null 2>&1 || useradd -m -s /bin/bash $User
echo "build user: $User"
"@
	Write-Step "Ready. Next: .\build.ps1 test   or   .\build.ps1 all"
}

function Invoke-Test {
	Assert-Ready
	Write-Step 'App tests (build, copy tests, UI screenshots)'
	Invoke-Wsl @"
$Sync
bash tests/host-test.sh output/host-test
D="`$SRC/output/host-test"
rm -rf "`$D"; mkdir -p "`$D"
cp -r output/host-test/screens "`$D/"
cp output/host-test/*.txt output/host-test/*.log "`$D/" 2>/dev/null || true
echo "==> screenshots: output/host-test/screens"
"@
}

function Invoke-Image {
	Assert-Ready
	Write-Step 'SD card image (45-120 minutes the first time, much less afterwards)'
	$jobsEnv = ''
	if ($Jobs -gt 0) { $jobsEnv = "export JOBS=$Jobs" }
	Invoke-Wsl @"
$Sync
$jobsEnv
BOARD=$Board ./build.sh all
D="`$SRC/output/$Board/deploy"
mkdir -p "`$D"
cp output/$Board/deploy/* "`$D/"
echo "==> release files: output/$Board/deploy"
"@
}

function Invoke-Qemu {
	Assert-Ready
	Write-Step 'QEMU boot test of the built image'
	Invoke-Wsl @"
$Sync
img=`$(ls output/$Board/deploy/BSCopy-*-RPi3B.img 2>/dev/null | tail -n 1)
[ -n "`$img" ] || { echo "no image built yet: run .\\build.ps1 image" >&2; exit 1; }
rc=0
bash tests/qemu-smoke.sh "`$img" output/$Board/build/images output/$Board/deploy/qemu-serial.log || rc=`$?
mkdir -p "`$SRC/output/$Board/deploy"
cp output/$Board/deploy/qemu-serial.log "`$SRC/output/$Board/deploy/" 2>/dev/null || true
exit `$rc
"@
}

switch ($Command) {
	'setup' { Invoke-Setup }
	'test' { Invoke-Test }
	'image' { Invoke-Image }
	'qemu' { Invoke-Qemu }
	'all' {
		Invoke-Test
		Invoke-Image
		Invoke-Qemu
		Write-Step 'All checks passed: app tests, image build, QEMU boot test'
	}
	'shell' {
		Assert-Ready
		& wsl.exe -d $Distro -u $User --cd "/home/$User/BSCopy"
	}
	'clean' {
		Assert-Ready
		Invoke-Wsl 'rm -rf "$HOME/BSCopy/output"; echo "removed ~/BSCopy/output (downloads in ~/BSCopy/.cache kept)"'
	}
	default {
		Get-Content -LiteralPath $PSCommandPath -TotalCount 26 | ForEach-Object { $_ -replace '^# ?', '' }
	}
}
