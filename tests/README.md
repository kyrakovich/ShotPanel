# Локальная проверка ShotPanel

Тест собирается отдельно на Windows x64, мод и служба Windhawk для запуска теста не нужны. Нужен компилятор из **Windhawk 2.0.0-alpha.5 → Development Tools**. Все карточки и изображения создаются в тесте. Тест использует неактивный рабочий стол, не назначает глобальных сочетаний клавиш, не читает историю Windows и заменяет запись в буфер тестовым получателем. Файлы теста остаются в `build`.

Сохраните репозиторий локально и выполните этот блок из его корня в PowerShell. Если Windhawk находится в другой папке, укажите её в `$wh`.

```powershell
$ErrorActionPreference = 'Stop'
$wh = "$env:ProgramFiles\Windhawk"
$compiler = Join-Path $wh 'Compiler'
$out = New-Item -ItemType Directory -Force -Path 'build\native'
$flags = @(
    '-std=c++23', '-O2', '-target', 'x86_64-w64-mingw32',
    '-DUNICODE', '-D_UNICODE', '-DWINVER=0x0A00', '-D_WIN32_WINNT=0x0A00',
    '-D_WIN32_IE=0x0A00', '-DNTDDI_VERSION=0x0A000008', '-D__USE_MINGW_ANSI_STDIO=0',
    '-DWH_MOD', '-DWH_EDITING', '-include', 'windhawk_api.h'
)
$libs = @(
    '-lole32', '-luuid', '-lshell32', '-lshlwapi', '-lshcore', '-lcomdlg32',
    '-lgdi32', '-luser32', '-ldwmapi', '-ld2d1', '-ldwrite', '-lwindowscodecs',
    '-lruntimeobject', '-lwindowsapp', '-lwtsapi32', '-lpsapi'
)
& "$compiler\bin\clang++.exe" @flags 'tests\native.cpp' @libs -o "$out\check.exe"
if ($LASTEXITCODE) { throw "Ошибка сборки $LASTEXITCODE" }
foreach ($lib in 'libc++.dll', 'libunwind.dll', 'libwinpthread-1.dll') {
    Copy-Item -LiteralPath "$compiler\x86_64-w64-mingw32\bin\$lib" -Destination $out -Force
}
Copy-Item "$wh\ModsRuntime\64\*.whl" -Destination $out -Force
& "$out\check.exe"
if ($LASTEXITCODE) { throw "Ошибка проверки $LASTEXITCODE" }
```

Проверяются выбор и перестановка, вкладки, Unicode, размеры и порядок PNG в `CF_HDROP` и OLE, очистка старых файлов, окно, повторные открытия, освобождение ресурсов, отмена заданий, блокировка сеанса и остановка фонового потока. Тестовые изображения записываются в `build\test-results`.

Время в консоли измеряется от вызова переключения до отрисовки окна через `UpdateWindow` для 25 уже подготовленных карточек. Результат зависит от ПК. В измерение не входят начальное чтение системного журнала, задержка клавиатуры и вывод кадра монитором. Счётчики памяти относятся ко всему тестовому процессу. Доставку сочетаний клавиш и вставку в конкретный мессенджер нужно проверять отдельно.
