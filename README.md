# ResQ-Locator

Find nearby emergency services on a schematic Bengaluru map. A two-dimensional KD-tree in C powers nearest-neighbor and radius searches, spatial partitions and a comparison with brute force.

**Demo only.** The 40 built-in service records use approximate coordinates. The displayed distances are straight-line estimates. The map does not provide driving directions.

## Using the map

- Choose a location preset, enter coordinates or click an empty map area.
- Click a red **H** or a numbered hospital result to see its name and distance from your current location. Press Enter or Space on a focused hospital to open it and Escape to dismiss it.
- Scroll over the map to zoom, drag to pan, or use the zoom and reset buttons.
- Select a category and search mode. Enable colored KD-tree splits to see the partition boundaries.

## Run locally

With MinGW GCC on Windows, double-click `Start-ResQ.cmd` or run these commands from the project folder.

```powershell
gcc -std=c11 -Wall -Wextra -Wpedantic resq_web.c -o resq_web.exe -lws2_32 -lm
.\resq_web.exe
```

On Linux, use GCC.

```sh
gcc -std=c11 -Wall -Wextra -Wpedantic resq_web.c -o resq_web -lm
./resq_web
```

Open [localhost:8080](http://localhost:8080). The native C server binds to loopback and saves added services in `services.csv`. The terminal version is in `resq_locator.c`.

## Browser build

The hosted version uses the same C request handlers compiled to WebAssembly. The browser adapter passes form inputs to C, renders the returned HTML and saves the virtual CSV in browser storage. Added services stay in the current browser and origin. Clearing site data removes them.

With the Emscripten SDK activated, run `./build-web.ps1` from PowerShell. Serve the generated `dist/` directory with a static web server or deploy it with `vercel --cwd dist --prod`. Rebuild before each deployment. The native executable, local CSV and SDK are excluded from the site.

## Checks

Run `python tests/run_tests.py` with Python 3 and GCC. The isolated regression suites compare KD-tree answers with brute force and exercise HTTP routes, marker distances, CSV persistence and input validation. After building the site, run `node tests/browser-build.mjs` to check the compiled WebAssembly engine. See [README.txt](README.txt) for implementation details.
