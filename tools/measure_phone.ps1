# Installs the app on a phone, runs its measuring, and brings back what it found:
#   powershell -File tools\measure_phone.ps1 -Out docs\phone\<name> [-Serial <adb serial>] [-Rounds n] [-District | -House]
# Needs both builds (README.md). The phone must be unlocked and stay so, with the app in front, until the script ends.
# -Out gets log.txt, batches.csv, phone.txt (what phone, how warm before and after) and a PNG of each kind of lighting,
# compared with the path-traced reference. -District: the district is measured in the room's place; its pictures are
# compared with those that phone_rehearsal takes of it on this PC. -House: the same with the home (src/home.h). No serial: the only phone there is.
# -HeatMinutes n: in place of all that, the district's street stays on the screen for n minutes (at -Percent of the
# screen's size), and -Out gets heat.csv (frames, from the app) and warmth.csv (temperatures, battery, slowing down).
# -NoInstall: the app that is on the phone already is this one.
param(
	[Parameter(Mandatory = $true)][string]$Out,
	[string]$Serial = "",
	[int]$Rounds = 0,
	[switch]$District,
	[switch]$House,
	[switch]$NoInstall,
	[int]$TimeoutSeconds = 0,
	[int]$HeatMinutes = 0,
	[int]$Percent = 60,
	[string]$Build = "build",
	[string]$AndroidBuild = "build-android"
)
$ErrorActionPreference = "Stop"
$repo = Split-Path $PSScriptRoot
# The district's frames take a phone longer.
if (-not $Rounds) { $Rounds = if ($District) { 8 } elseif ($House) { 20 } else { 30 } }
if (-not $TimeoutSeconds) { $TimeoutSeconds = if ($HeatMinutes) { $HeatMinutes * 60 + 300 } elseif ($District) { 1800 } else { 900 } }
$package = "com.aifilament.phone"
$sdk = if ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { "$env:LOCALAPPDATA\Android\Sdk" }
$adb = "$sdk\platform-tools\adb.exe"
$bin = Join-Path $repo "$Build\bin"
$room = Join-Path $repo "$AndroidBuild\assets\test.room"
$district_file = Join-Path $repo "$AndroidBuild\assets\test.district"
$home_file = Join-Path $repo "$AndroidBuild\assets\test.home"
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

if (-not $NoInstall) { Invoke-Adb install -r (Join-Path $repo "$AndroidBuild\AI_Filament.apk") | Out-Host }
$about = @("measured: $(Get-Date -Format 'yyyy-MM-dd HH:mm')", ("phone: " + ((Invoke-Adb shell "getprop ro.product.manufacturer; getprop ro.product.model; getprop ro.build.version.release") -join ", ")))
$about += "low power mode: " + (Invoke-Adb shell "settings get global low_power" | Out-String).Trim()
$about += "-- before"
$about += Get-Heat
Invoke-Adb shell "am force-stop $package" | Out-Null
Invoke-Adb shell "run-as $package sh -c 'rm -f files/*'" | Out-Null # An earlier run's.
Invoke-Adb shell "am start -W -n $package/android.app.NativeActivity -e rounds $Rounds$(if ($District) { ' -e scene district' })$(if ($House) { ' -e scene home' })$(if ($HeatMinutes) { " -e heat $HeatMinutes -e percent $Percent" })" | Out-Host
# Meanwhile, on the PC. Start-Process, as PowerShell does not wait for a program with windows by itself.
$scratch = Join-Path $repo "$Build\phone-pictures"
New-Item -ItemType Directory -Force $scratch | Out-Null
$began = Get-Date
# One line of the phone's own sensors. Status: 0 not slowed down, 1 light, 2 moderate, 3 severe.
function Add-Warmth {
	$said = & $adb -s $Serial shell "dumpsys thermalservice; dumpsys battery"
	$now = @(); $in = $false
	foreach ($line in $said) {
		if ($line -match "Current temperatures from HAL") { $in = $true } elseif ($line -match "Current cooling devices") { $in = $false }
		if ($in) { $now += $line }
	}
	function Get-Value([string]$name) { (@($now | Where-Object { $_ -match "mName=$name," } | ForEach-Object { if ($_ -match "mValue=([-0-9.]+)") { [double]$Matches[1] } }) | Measure-Object -Maximum).Maximum }
	function Get-Match([string]$pattern) { foreach ($line in $said) { if ($line -match $pattern) { return $Matches[1] } } } # Nothing where a phone does not say.
	$status = Get-Match "Thermal Status: (\d+)"
	$cooling = @($said | Where-Object { $_ -match "CoolingDevice\{mValue=([1-9]\d*), .*mName=([^}]+)\}" } | ForEach-Object { $null = $_ -match "mValue=(\d+), .*mName=([^}]+)\}"; "$($Matches[2])=$($Matches[1])" } | Sort-Object -Unique) -join " "
	$level = Get-Match "^\s*level: (\d+)"
	$power = [bool]($said | Select-String "powered: true")
	Add-Content -Encoding Ascii (Join-Path $Out "warmth.csv") ([string]::Format([Globalization.CultureInfo]::InvariantCulture, "{0:0},{1},{2},{3},{4},{5},{6},{7},{8}",
		((Get-Date) - $began).TotalSeconds, (Get-Value "battery"), (Get-Value "skin"), (Get-Value "gpu"), (Get-Value "CPU\d"), $status, $cooling, $level, [int]$power))
}
if ($HeatMinutes) {
	Set-Content -Encoding Ascii (Join-Path $Out "warmth.csv") "seconds,battery_c,skin_c,gpu_c,cpu_c,status,cooling,battery_level,on_charger"
} elseif ($District) {
	$lab = Start-Process "$bin\phone_rehearsal.exe" -PassThru -WindowStyle Hidden -WorkingDirectory $repo -RedirectStandardOutput "$scratch\lab.log" -ArgumentList (
		"`"$bin\materials`" `"$district_file`" `"$scratch\district`" --rounds 1 --batch 0.02")
} elseif ($House) {
	$lab = Start-Process "$bin\phone_rehearsal.exe" -PassThru -WindowStyle Hidden -WorkingDirectory $repo -RedirectStandardOutput "$scratch\lab.log" -ArgumentList (
		"`"$bin\materials`" `"$home_file`" `"$scratch\home`" --rounds 1 --batch 0.02")
} else {
	Remove-Item "$scratch\reference.png" -ErrorAction SilentlyContinue
	$lab = Start-Process "$bin\AI_Filament.exe" -PassThru -WindowStyle Hidden -WorkingDirectory $repo -ArgumentList ("--hidden --no-settings " +
		"--resolution 1280x720 --technique `"Path-traced reference`" --frames 600 --save-view `"$scratch\reference.png`" --log `"$scratch\lab.log`"")
}
if ($lab) { $null = $lab.Handle } # Without it, ExitCode stays empty.
$next = Get-Date
$end = (Get-Date).AddSeconds($TimeoutSeconds)
while ($true) {
	Start-Sleep -Seconds 3
	if ($HeatMinutes -and (Get-Date) -ge $next) { Add-Warmth; $next = (Get-Date).AddSeconds(30) }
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
if ($HeatMinutes) {
	Invoke-Adb shell "am force-stop $package" | Out-Null # It would go on drawing, and warming the phone.
	Copy-FromPhone "heat.csv" (Join-Path $Out "heat.csv")
	Get-Content (Join-Path $Out "heat.csv") | Out-Host
	return
}
Copy-FromPhone "batches.csv" (Join-Path $Out "batches.csv")

if (-not $lab.WaitForExit(120000) -or $lab.ExitCode -ne 0) { throw "the lab could not make the reference picture; see $scratch\lab.log" }
$compared = if ($District) {
	foreach ($eye in "street", "above") {
		Copy-FromPhone "${eye}_table_1280x720.rgba32f" "$scratch\$eye.rgba32f"
		Invoke-Program "$bin\show_picture.exe" @("$scratch\$eye.rgba32f", "1280", "720", $district_file, "$Out\$eye.png", $eye) | Out-Null
		Invoke-Program "$bin\show_picture.exe" @("$scratch\district\${eye}_table_1280x720.rgba32f", "1280", "720", $district_file, "$scratch\$eye.png", $eye) | Out-Null
		"PICTURE $eye against this PC's: " + (Invoke-Program (Join-Path $repo "$Build\tests\compare_images.exe") @("$Out\$eye.png", "$scratch\$eye.png"))
	}
} elseif ($House) {
	foreach ($name in "living_baked", "living_live", "store_baked", "store_live") {
		$eye = $name.Split("_")[0]
		Copy-FromPhone "${name}_1280x720.rgba32f" "$scratch\$name.rgba32f"
		Invoke-Program "$bin\show_picture.exe" @("$scratch\$name.rgba32f", "1280", "720", "home", "$Out\$name.png", $eye) | Out-Null
		Invoke-Program "$bin\show_picture.exe" @("$scratch\home\${name}_1280x720.rgba32f", "1280", "720", "home", "$scratch\$name.png", $eye) | Out-Null
		"PICTURE $name against this PC's: " + (Invoke-Program (Join-Path $repo "$Build\tests\compare_images.exe") @("$Out\$name.png", "$scratch\$name.png"))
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
