# Build a static site with Emscripten. Only dist/ goes to the web host.
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory -Force -Path dist | Out-Null
    $compiler = if (Get-Command emcc -ErrorAction SilentlyContinue) {
        'emcc'
    } else {
        Join-Path $PSScriptRoot '..\emsdk\upstream\emscripten\emcc.exe'
    }
    & $compiler resq_web.c -std=c11 -Wall -Wextra -Wpedantic -O2 --no-entry `
        -sMODULARIZE=1 -sEXPORT_ES6=1 '-sEXPORTED_RUNTIME_METHODS=ccall,FS' `
        -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576 -o dist/resq.mjs
    if ($LASTEXITCODE -ne 0) { throw 'Compilation failed' }
    Copy-Item -LiteralPath 'style.css','map.js','web/index.html','web/browser.mjs','web/vercel.json' -Destination dist -Force
    Set-Content -LiteralPath dist/.vercelignore -Value '.env*','.git*','.vercel/' -Encoding ascii
} finally {
    Pop-Location
}
