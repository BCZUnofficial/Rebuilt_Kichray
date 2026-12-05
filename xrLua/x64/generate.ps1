[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Source,
    [Parameter(Mandatory)][string]$Output,
    [Parameter(Mandatory)][string]$VCTools,
    [Parameter(Mandatory)][string]$CompilerIncludes,
    [Parameter(Mandatory)][string]$CompilerLibraries
)
$ErrorActionPreference = 'Stop'
$src = (Resolve-Path (Join-Path $Source 'src')).Path
$dasm = (Resolve-Path (Join-Path $Source 'dynasm')).Path
$tools = (Resolve-Path (Join-Path $VCTools 'bin/Hostx64/x64')).Path
$null = New-Item -ItemType Directory -Force -Path $Output, (Join-Path $Output 'jit')
$gen = (Resolve-Path $Output).Path
$env:INCLUDE = $CompilerIncludes
$env:LIB = $CompilerLibraries
$env:PATH = "$tools;$env:PATH"

function Invoke-Tool($exe, $arguments) {
    & $exe @arguments
    if ($LASTEXITCODE -ne 0) { throw "$exe failed ($LASTEXITCODE)" }
}

Push-Location -LiteralPath $gen
try {
    $compile = @('/nologo', '/O2', '/MD', '/D_CRT_SECURE_NO_WARNINGS')
    Invoke-Tool "$tools\cl.exe" ($compile + @("$src\host\minilua.c", '/Fe:minilua.exe'))
    & '.\minilua.exe'
    if ($LASTEXITCODE -ne 8) { throw 'Expected an AMD64 minilua host' }
    Invoke-Tool '.\minilua.exe' @("$dasm\dynasm.lua", '-LN', '-D', 'WIN', '-D', 'JIT', '-D', 'FFI', '-D', 'P64', '-o', 'buildvm_arch.h', "$src\vm_x64.dasc")
    $buildvm = (Get-ChildItem -LiteralPath "$src\host" -Filter 'buildvm*.c' -File | Sort-Object Name).FullName
    Invoke-Tool "$tools\cl.exe" ($compile + @('/DLUAJIT_ENABLE_GC64', "/I$src", "/I$dasm", "/I$gen", '/Fe:buildvm.exe') + $buildvm)
    $libs = 'base','math','bit','string','table','io','os','package','debug','jit','ffi','buffer' | ForEach-Object {"$src\lib_$_.c"}
    Invoke-Tool '.\buildvm.exe' @('-m', 'peobj', '-o', 'lj_vm.obj')
    foreach ($mode in 'bcdef','ffdef','libdef','recdef') {
        Invoke-Tool '.\buildvm.exe' (@('-m', $mode, '-o', "lj_${mode}.h") + $libs)
    }
    Invoke-Tool '.\buildvm.exe' (@('-m', 'vmdef', '-o', 'jit\vmdef.lua') + $libs)
    Invoke-Tool '.\buildvm.exe' @('-m', 'folddef', '-o', 'lj_folddef.h', "$src\lj_opt_fold.c")
} finally {
    Pop-Location
}
