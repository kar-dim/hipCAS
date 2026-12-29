@echo off
setlocal
set "SCRIPT_DIR=%~dp0"
set "CLANG_FORMAT="

if exist "%SCRIPT_DIR%clang-format.exe" set "CLANG_FORMAT=%SCRIPT_DIR%clang-format.exe"

if not defined CLANG_FORMAT (
    for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath 2^>nul`) do (
        if exist "%%i\VC\Tools\Llvm\x64\bin\clang-format.exe" set "CLANG_FORMAT=%%i\VC\Tools\Llvm\x64\bin\clang-format.exe"
    )
)

if not defined CLANG_FORMAT (
    for /f "delims=" %%i in ('where clang-format 2^>nul') do (
        if not defined CLANG_FORMAT set "CLANG_FORMAT=%%i"
    )
)

if not defined CLANG_FORMAT if defined HIP_PATH (
    if exist "%HIP_PATH%bin\clang-format.exe" set "CLANG_FORMAT=%HIP_PATH%bin\clang-format.exe"
)

if not defined CLANG_FORMAT (
    echo [hipCAS] Error: clang-format.exe not found.
    exit /b 1
)

set "FORMAT_TARGET=%~1"

powershell -NoProfile -ExecutionPolicy Bypass -Command "$ErrorActionPreference = 'Stop'; Set-Location -LiteralPath $env:SCRIPT_DIR; $roots = if ($env:FORMAT_TARGET) { $env:FORMAT_TARGET } else { 'hipCAS-Lib', 'hipCAS-GUI' }; $files = @(Get-ChildItem -LiteralPath $roots -Recurse -File | Where-Object { $_.Extension -in '.h','.hpp','.cpp' -and $_.FullName.Substring($env:SCRIPT_DIR.Length - 1) -notmatch '\\(libs|x64)\\' } | ForEach-Object { $_.FullName }); for ($first = 0; $first -lt $files.Count; $first += 100) { $batch = $files[$first..([Math]::Min($first + 99, $files.Count - 1))]; & $env:CLANG_FORMAT -i --style=file $batch; if ($LASTEXITCODE -ne 0) { throw \"clang-format failed\" } }"

if errorlevel 1 exit /b %errorlevel%
endlocal
