# Подготовка рабочего места HSL-TMP: инструменты, переменные окружения, git, пробная сборка.
#
# Запуск из корня проекта (D:\Hardware\termometr), PowerShell:
#   powershell -ExecutionPolicy Bypass -File tools\setup_dev.ps1
#
# Что делает:
#   1. Ищет git, cmake, ninja, arm-none-eabi-gcc, STM32_Programmer_CLI, ST-LINK_gdbserver, python.
#      Недостающие git/cmake/ninja/arm-none-eabi-gcc ставит через winget (спросит разрешение UAC).
#   2. Записывает пути в переменные окружения пользователя:
#      ARM_TOOLCHAIN_DIR, HSL_CUBEPROG_BIN, HSL_STLINK_GDBSERVER.
#   3. Ставит pyserial, если его нет; копирует настройки VS Code из tools\vscode в .vscode
#      (уже существующие файлы в .vscode не перезаписывает).
#   4. Создаёт репозиторий git (ветка main), первый коммит и метку fw-h750-0.5.
#      Если репозиторий уже есть — только показывает его состояние.
#   5. Собирает прошивку (cmake --preset release).
#
# Повторный запуск безопасен.

param(
    [string]$StRoot = "C:\ST",   # где установлены STM32CubeIDE / STM32CubeCLT
    [switch]$NoInstall,          # не ставить ничего через winget, только искать
    [switch]$NoGit,              # не трогать git
    [switch]$NoBuild             # не собирать
)

$ErrorActionPreference = "Continue"   # ошибки внешних программ проверяются по коду возврата
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$Root = Split-Path -Parent $PSScriptRoot
Set-Location $Root

function Say($msg)  { Write-Host "== $msg" -ForegroundColor Cyan }
function Ok($msg)   { Write-Host "   OK  $msg" -ForegroundColor Green }
function Warn($msg) { Write-Host "   !!  $msg" -ForegroundColor Yellow }

function Refresh-Path {
    $m = [Environment]::GetEnvironmentVariable("Path", "Machine")
    $u = [Environment]::GetEnvironmentVariable("Path", "User")
    $env:Path = "$m;$u"
}

# Первый существующий файл: сначала PATH, затем шаблоны путей (допускаются * в каталогах)
function Find-Tool([string]$exe, [string[]]$patterns) {
    $c = Get-Command $exe -ErrorAction SilentlyContinue
    if ($c) { return $c.Source }
    foreach ($p in $patterns) {
        $f = Get-ChildItem -Path $p -ErrorAction SilentlyContinue |
             Sort-Object FullName -Descending | Select-Object -First 1
        if ($f) { return $f.FullName }
    }
    return $null
}

function Winget-Install([string]$id) {
    if ($NoInstall) { Warn "установка $id пропущена (-NoInstall)"; return }
    if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
        Warn "winget не найден; установите $id вручную"; return
    }
    Write-Host "   установка $id через winget..."
    winget install --id $id -e --silent --accept-package-agreements --accept-source-agreements
    Refresh-Path
}

$ProgX86 = ${env:ProgramFiles(x86)}
$Prog    = $env:ProgramFiles

# ---------------------------------------------------------------- 1. Инструменты
Say "Поиск инструментов"

$git = Find-Tool "git.exe" @("$Prog\Git\cmd\git.exe")
if (-not $git) { Winget-Install "Git.Git"; $git = Find-Tool "git.exe" @("$Prog\Git\cmd\git.exe") }
if ($git) { Ok "git: $git" } else { Warn "git не найден" }

$cmake = Find-Tool "cmake.exe" @("$Prog\CMake\bin\cmake.exe", "$StRoot\STM32CubeCLT*\CMake\bin\cmake.exe")
if (-not $cmake) { Winget-Install "Kitware.CMake"; $cmake = Find-Tool "cmake.exe" @("$Prog\CMake\bin\cmake.exe") }
if ($cmake) { Ok "cmake: $cmake" } else { Warn "cmake не найден" }

$ninja = Find-Tool "ninja.exe" @("$StRoot\STM32CubeCLT*\Ninja\bin\ninja.exe")
if (-not $ninja) { Winget-Install "Ninja-build.Ninja"; $ninja = Find-Tool "ninja.exe" @() }
if ($ninja) { Ok "ninja: $ninja" } else { Warn "ninja не найден" }

$gccPatterns = @(
    "$ProgX86\Arm GNU Toolchain arm-none-eabi\*\bin\arm-none-eabi-gcc.exe",
    "$Prog\Arm GNU Toolchain arm-none-eabi\*\bin\arm-none-eabi-gcc.exe",
    "$Prog\Arm\GNU Toolchain*\bin\arm-none-eabi-gcc.exe",
    "$StRoot\STM32CubeCLT*\GNU-tools-for-STM32\bin\arm-none-eabi-gcc.exe",
    "$StRoot\STM32CubeIDE*\STM32CubeIDE\plugins\*gnu-tools-for-stm32*\tools\bin\arm-none-eabi-gcc.exe"
)
$gcc = Find-Tool "arm-none-eabi-gcc.exe" $gccPatterns
if (-not $gcc) { Winget-Install "Arm.GnuArmEmbeddedToolchain"; $gcc = Find-Tool "arm-none-eabi-gcc.exe" $gccPatterns }
if ($gcc) { Ok "arm-none-eabi-gcc: $gcc" } else { Warn "arm-none-eabi-gcc не найден" }

$prog = Find-Tool "STM32_Programmer_CLI.exe" @(
    "$Prog\STMicroelectronics\STM32Cube\STM32CubeProgrammer\bin\STM32_Programmer_CLI.exe",
    "$StRoot\STM32CubeCLT*\STM32CubeProgrammer\bin\STM32_Programmer_CLI.exe",
    "$StRoot\STM32CubeIDE*\STM32CubeIDE\plugins\*cubeprogrammer*\tools\bin\STM32_Programmer_CLI.exe"
)
if ($prog) { Ok "STM32_Programmer_CLI: $prog" } else { Warn "STM32CubeProgrammer не найден: запись из VS Code работать не будет" }

$gdbsrv = Find-Tool "ST-LINK_gdbserver.exe" @(
    "$StRoot\STM32CubeCLT*\STLink-gdb-server\bin\ST-LINK_gdbserver.exe",
    "$StRoot\STM32CubeIDE*\STM32CubeIDE\plugins\*stlink-gdb-server*\tools\bin\ST-LINK_gdbserver.exe"
)
if ($gdbsrv) { Ok "ST-LINK_gdbserver: $gdbsrv" } else { Warn "ST-LINK_gdbserver не найден (нужен для отладки; есть в STM32CubeIDE и STM32CubeCLT). Если CubeIDE стоит не в $StRoot, запустите с -StRoot <путь>" }

$python = Find-Tool "python.exe" @()
if ($python) { Ok "python: $python" } else { Warn "python не найден: tools\hsl.py и check_ports.py работать не будут" }

# ---------------------------------------------------------------- 2. Переменные окружения
Say "Переменные окружения пользователя"
function Set-UserVar($name, $value) {
    if (-not $value) { return }
    [Environment]::SetEnvironmentVariable($name, $value, "User")
    Set-Item -Path "env:$name" -Value $value
    Ok "$name = $value"
}
if ($gcc)    { Set-UserVar "ARM_TOOLCHAIN_DIR"    (Split-Path -Parent $gcc) }
if ($prog)   { Set-UserVar "HSL_CUBEPROG_BIN"     (Split-Path -Parent $prog) }
if ($gdbsrv) { Set-UserVar "HSL_STLINK_GDBSERVER" $gdbsrv }

# ninja и cmake должны быть в PATH для VS Code; если найдены вне PATH — добавить каталог в PATH пользователя
foreach ($t in @($cmake, $ninja)) {
    if ($t -and -not (Get-Command (Split-Path -Leaf $t) -ErrorAction SilentlyContinue)) {
        $dir = Split-Path -Parent $t
        $u = [Environment]::GetEnvironmentVariable("Path", "User")
        if (($u -split ";") -notcontains $dir) {
            [Environment]::SetEnvironmentVariable("Path", "$u;$dir", "User")
            Ok "в PATH добавлено: $dir"
        }
        $env:Path = "$env:Path;$dir"
    }
}

# ---------------------------------------------------------------- 3. pyserial
if ($python) {
    & $python -c "import importlib.util,sys; sys.exit(0 if importlib.util.find_spec('serial') else 1)"
    if ($LASTEXITCODE -ne 0) {
        Say "Установка pyserial"
        & $python -m pip install --user pyserial
    } else { Ok "pyserial установлен" }
}

# ---------------------------------------------------------------- 3a. Настройки VS Code
Say "Настройки VS Code"
$vsSrc = Join-Path $PSScriptRoot "vscode"
$vsDst = Join-Path $Root ".vscode"
New-Item -ItemType Directory -Force -Path $vsDst | Out-Null
foreach ($f in Get-ChildItem -Path $vsSrc -Filter *.json) {
    $d = Join-Path $vsDst $f.Name
    if (Test-Path $d) {
        if ((Get-FileHash $d).Hash -ne (Get-FileHash $f.FullName).Hash) {
            Warn ".vscode\$($f.Name) уже есть и отличается от tools\vscode — оставлен как есть"
        } else { Ok ".vscode\$($f.Name) актуален" }
    } else {
        Copy-Item $f.FullName $d
        Ok ".vscode\$($f.Name) создан"
    }
}

# ---------------------------------------------------------------- 4. git
if (-not $NoGit -and $git) {
    Say "Репозиторий git"
    if (Test-Path (Join-Path $Root ".git")) {
        Ok "репозиторий уже есть"
        & $git -C $Root status --short --branch
    } else {
        $name  = & $git config --global user.name
        $email = & $git config --global user.email
        if (-not $name)  { $name  = Read-Host "Имя автора для git (user.name)";  & $git config --global user.name  $name }
        if (-not $email) { $email = Read-Host "Почта автора для git (user.email)"; & $git config --global user.email $email }

        & $git -C $Root init -b main
        & $git -C $Root config core.autocrlf false
        & $git -C $Root config core.eol lf          # файлы на диске остаются с LF, как их пишут KiCad и инструменты
        & $git -C $Root config core.quotepath false
        & $git -C $Root add -A
        Write-Host ""
        & $git -C $Root status --short | Measure-Object | ForEach-Object { Ok "файлов в первом коммите: $($_.Count)" }

        $msgFile = Join-Path $env:TEMP "hsl_tmp_first_commit.txt"
        $utf8 = New-Object System.Text.UTF8Encoding($false)   # UTF-8 без BOM
        [IO.File]::WriteAllLines($msgFile, [string[]]@(
            "Начальное состояние проекта HSL-TMP",
            "",
            "Схемы и карты монтажа ред. 0.2-0.8, документы, ТЗ на SCPI и индикацию,",
            "прошивка F103 0.1 и прошивка H750 0.5 (USB CDC, USART1, АЦП, 1-Wire, DHT22).",
            "Сборка H750 переведена на GCC + CMake + Ninja, настройки VS Code для",
            "сборки, записи по SWD/DFU и отладки через ST-Link.",
            "",
            "Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>",
            "Claude-Session: https://claude.ai/code/session_01UbQ9amzeUUTrQ9JSazCnTY"
        ), $utf8)
        & $git -C $Root commit -q -F $msgFile
        if ($LASTEXITCODE -ne 0) { Warn "коммит не создан"; exit 1 }
        [IO.File]::WriteAllLines($msgFile, [string[]]@("Прошивка H750 0.5: отладочная, перед переходом на рабочую"), $utf8)
        & $git -C $Root tag -a fw-h750-0.5 -F $msgFile
        Remove-Item $msgFile
        & $git -C $Root log --oneline --decorate -1
    }
}

# ---------------------------------------------------------------- 5. Пробная сборка
if (-not $NoBuild -and $cmake -and $ninja -and $gcc) {
    Say "Пробная сборка (release)"
    Push-Location (Join-Path $Root "firmware_h750")
    try {
        & $cmake --preset release
        & $cmake --build --preset release
        if ($LASTEXITCODE -eq 0) { Ok "собрано: firmware_h750\build\release\hsl_tmp_h750.hex" }
    } finally { Pop-Location }
}

Say "Готово"
Write-Host "   Перезапустите VS Code, чтобы он увидел новые переменные окружения и PATH."
Write-Host "   Откройте в VS Code папку $Root и поставьте рекомендуемые расширения (CMake Tools, C/C++, Cortex-Debug)."
