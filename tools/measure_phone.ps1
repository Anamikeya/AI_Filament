# Installs the app on a phone, runs its measuring, and brings back what it found:
#   powershell -File tools\measure_phone.ps1 -Out docs\phone\<name> [-Serial <adb serial>] [-Rounds n] [-District]
# Needs both builds (README.md). The phone must be unlocked and stay so, with the app in front, until the script ends.
# -Out gets log.txt, batches.csv, phone.txt (what phone, how warm before and after) and a PNG of each kind of lighting,
# compared with the path-traced reference. -District: the district is measured in the room's place; its pictures are
# compared with those that phone_rehearsal takes of it on this PC. No serial: the only phone there is.
param(
	[Parameter(Mandatory = $true)][string]$Out,
	[string]$Serial = "",
	[int]$Rounds = 0,
	[switch]$District,
	[int]$TimeoutSeconds = 0,
	[string]$Build = "build",
	[string]$AndroidBuild = "build-android"
)
$ErrorActionPreference = "Stop"
$repo = Split-Path $PSScriptRoot
# The district's frames take a phone longer.
if (-not $Rounds) { $Rounds = if ($District) { 8 } else { 30 } }
if (-not $TimeoutSeconds) { $TimeoutSeconds = if ($District) { 1800 } else { 900 } }
$package = "com.aifilament.phone"
$sdk = if ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { "$env:LOCALAPPDATA\Android\Sdk" }
$adb = "$sdk\platform-tools\adb.exe"
$bin = Join-Path $repo "$Build\bin"
$room = Join-Path $repo "$AndroidBuild\assets\test.room"
$district_file = Join-Path $repo "$AndroidBuild\assets\test.district"
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path

function Invoke-Program([string]$exe, [string[]]$arguments) {
	$said = & $exe @arguments
	if ($LASTEXITCODE -ne 0) { throw "$([IO.Path]::GetFileName($exe)) $($arguments -join ' '): exit code $LASTEXITCODE. $said" }
	$said
}
if (-not $Serial) {
	$phones = @(& $adb devices | Where-Object { $_ -match "^(\S+)\s+device$" } | ForEach-Object { ($_ -split "\s+")[0] })
	if ($phones.Count -ne 1) { throw "$($phones.Count) phones are connected; name one with -Serial: $($phones -join ', ')" }
	$Serial = $phones[0]
	$maker = (& $adb -s $Serial shell getprop ro.product.manufacturer | Out-String).Trim()
	if ($maker -match "^(Oculus|Meta)$") { throw "the only device connected is a headset ($maker), not a phone; name it with -Serial to measure on it all the same" }
}
function Invoke-Adb { Invoke-Program $adb (@("-s", $Serial) + $args) }
# Only what the shell says; a command that fails on some phones is not worth stopping for.
function Get-Heat {
	"battery: " + ((& $adb -s $Serial shell "dumpsys battery | grep -E 'level|temperature|powered: true'") -join "; ").Trim()
	"thermal: " + ((& $adb -s $Serial shell "dumpsys thermalservice | grep -E 'Thermal Status|mName=(CPU|GPU|SKIN|skin|cpu|gpu)' | sort -u | head -20") -join "; ").Trim()
}

Invoke-Adb install -r (Join-Path $repo "$AndroidBuild\AI_Filament.apk") | Out-Host
$about = @("measured: $(Get-Date -Format 'yyyy-MM-dd HH:mm')", ("phone: " + ((Invoke-Adb shell "getprop ro.product.manufacturer; getprop ro.product.model; getprop ro.build.version.release") -join ", ")))
$about += "low power mode: " + (Invoke-Adb shell "settings get global low_power" | Out-String).Trim()
$about += "-- before"
$about += Get-Heat
Invoke-Adb shell "am force-stop $package" | Out-Null
Invoke-Adb shell "run-as $package sh -c 'rm -f files/*'" | Out-Null # An earlier run's.
Invoke-Adb shell "am start -W -n $package/android.app.NativeActivity -e rounds $Rounds$(if ($District) { ' -e scene district' })" | Out-Host
# Meanwhile, on the PC. Start-Process, as PowerShell does not wait for a program with windows by itself.
$scratch = Join-Path $repo "$Build\phone-pictures"
New-Item -ItemType Directory -Force $scratch | Out-Null
if ($District) {
	$lab = Start-Process "$bin\phone_rehearsal.exe" -PassThru -WindowStyle Hidden -WorkingDirectory $repo -RedirectStandardOutput "$scratch\lab.log" -ArgumentList (
		"`"$bin\materials`" `"$district_file`" `"$scratch\district`" --rounds 1 --batch 0.02")
} else {
	Remove-Item "$scratch\reference.png" -ErrorAction SilentlyContinue
	$lab = Start-Process "$bin\AI_Filament.exe" -PassThru -WindowStyle Hidden -WorkingDirectory $repo -ArgumentList ("--hidden --no-settings " +
		"--resolution 1280x720 --technique `"Path-traced reference`" --frames 600 --save-view `"$scratch\reference.png`" --log `"$scratch\lab.log`"")
}
$null = $lab.Handle # Without it, ExitCode stays empty.
$end = (Get-Date).AddSeconds($TimeoutSeconds)
while ($true) {
	Start-Sleep -Seconds 3
	$state = ((& $adb -s $Serial shell "run-as $package cat files/done 2>/dev/null; pidof $package") -join " ").Trim()
	if ($state -match "^(complete|interrupted|failed)") { break }
	if (-not $state) { & $adb -s $Serial shell "run-as $package cat files/log.txt" | Out-Host; throw "the app is no longer running" }
	if ((Get-Date) -gt $end) { & $adb -s $Serial shell "run-as $package cat files/log.txt" | Out-Host; throw "not done after $TimeoutSeconds seconds; the app is still open" }
}
$about += "-- after"
$about += "display: " + ((& $adb -s $Serial shell "dumpsys display | grep -oE 'renderFrameRate [0-9.]+|mActiveRenderFrameRate=[0-9.]+' | sort -u") -join "; ")
$about += Get-Heat
[IO.File]::WriteAllLines((Join-Path $Out "phone.txt"), $about)

# Through cmd: PowerShell 5.1 turns a program's bytes into text.
function Copy-FromPhone([string]$name, [string]$to) {
	cmd /c "`"$adb`" -s $Serial exec-out run-as $package cat files/$name > `"$to`""
	if ($LASTEXITCODE -ne 0 -or (Get-Item $to).Length -eq 0) { throw "could not bring back $name" }
}
Copy-FromPhone "log.txt" (Join-Path $Out "log.txt")
Get-Content (Join-Path $Out "log.txt") | Out-Host
if ($state -match "^failed") { throw "the app failed; its log is above" }
if ($state -match "^interrupted") { throw "the app left the screen while measuring: run it again" }
Copy-FromPhone "batches.csv" (Join-Path $Out "batches.csv")

if (-not $lab.WaitForExit(120000) -or $lab.ExitCode -ne 0) { throw "the lab could not make the reference picture; see $scratch\lab.log" }
$compared = if ($District) {
	foreach ($eye in "street", "above") {
		Copy-FromPhone "${eye}_table_1280x720.rgba32f" "$scratch\$eye.rgba32f"
		Invoke-Program "$bin\show_picture.exe" @("$scratch\$eye.rgba32f", "1280", "720", $district_file, "$Out\$eye.png", $eye) | Out-Null
		Invoke-Program "$bin\show_picture.exe" @("$scratch\district\${eye}_table_1280x720.rgba32f", "1280", "720", $district_file, "$scratch\$eye.png", $eye) | Out-Null
		"PICTURE $eye against this PC's: " + (Invoke-Program (Join-Path $repo "$Build\tests\compare_images.exe") @("$Out\$eye.png", "$scratch\$eye.png"))
	}
} else {
	foreach ($look in "engine_light", "one_light", "baked_two_layers", "baked_one_layer", "light_grid") {
		Copy-FromPhone "${look}_1280x720.rgba32f" "$scratch\$look.rgba32f"
		Invoke-Program "$bin\show_picture.exe" @("$scratch\$look.rgba32f", "1280", "720", $room, "$Out\$look.png") | Out-Null
		"PICTURE $look against the reference: " + (Invoke-Program (Join-Path $repo "$Build\tests\compare_images.exe") @("$Out\$look.png", "$scratch\reference.png"))
	}
}
[IO.File]::WriteAllLines((Join-Path $Out "pictures.txt"), $compared)
$compared
