ResQ-Locator  -  Nearest Emergency Services Finder (KD-tree)
=============================================================

BLACK + BLUE UI UPDATE
----------------------
  Black/navy panels, electric-blue controls and metallic silver headings.
  The city overview uses an original schematic Bengaluru SVG basemap, drawn
  by C in city_map.h: approximate neighborhoods, roads, a metro-style line,
  parks and lakes. No Google Maps tiles, API key or internet is needed.
  Geographic anchors use the same projection as service markers, so zoom,
  location selection, radius overlays and KD-tree splits stay aligned.
  Streets are illustrative. Solid black result connections are straight lines,
  not driving routes. Existing approximate demonstration records are retained.
  Windows: double-click Start-ResQ.cmd to compile and start the local server.
  Keep city_map.h beside resq_web.c when compiling.
  Verified on Windows/MinGW: warning-free C11 build, 28,191 C regression
  assertions and 44 HTTP/startup checks.

Two programs, one KD-tree engine, one data file (services.csv):

  resq_locator.c   terminal version (menu + ASCII map)
  resq_web.c       web version     (browser page, back end in C)
  style.css        the look of the web version
  map.js           local SVG zoom, panning and label placement


HOW TO RUN THE WEB VERSION
--------------------------
  Linux / macOS :  gcc resq_web.c -o resq_web -lm
                   ./resq_web
  Windows MinGW :  gcc resq_web.c -o resq_web.exe -lws2_32 -lm
                   resq_web.exe

  Then open  http://localhost:8080  in a browser.   (Ctrl+C stops it.)
  Another port:  ./resq_web 9000
  Start it from this folder with style.css and map.js next to the program.


HOW IT WORKS (say this to the teacher)
--------------------------------------
  browser --- HTTP request  /?lat=12.92&lon=77.49&mode=nearest&k=3 --->  resq_web.c
  browser <-- HTML page: result table + SVG map ----------------------  resq_web.c

  1. resq_web.c opens a small web server on 127.0.0.1 (this computer only).
  2. Every search is written in the page address (lat, lon, mode, type, k, r).
  3. The server runs the SAME KD-tree functions as the terminal version
     (knn / range) and writes the answer as HTML.
  4. C draws the SVG map, generates clickable location links and supplies
     results in rank order. The browser measures label widths and moves
     or hides crowded labels. All matches remain in the results table.
     Scroll over either map to zoom from 1x to 8x around the pointer.
     Drag while zoomed in to pan. Reset restores the starting view.

  The KD-tree engine and file-handling fixes are kept in sync with resq_locator.c:
    project, dist2, compass, kd_new, kd_insert, kd_build, kd_free, kd_height,
    kd_count_types, kd_collect, knn_consider, knn, range, cmp_hit,
    type_from_text, save_file, load_file, init_data, set_location, bounds_rec
  Only the section "WEB LAYER" in resq_web.c is new.


TERMINAL MENU  ->  WEB PAGE
---------------------------
  [1] Set my location       location buttons, latitude/longitude boxes,
                            or click an empty point on the map
                            Hospital pins show distance without relocating you.
  [2] Find nearest (K-NN)   "Nearest K"
  [3] Search within radius  "Within radius"
  [4] Add a new service     "Add a new service"  (kd_insert, saved to services.csv)
  [5] Map of all services   the map, always visible
  [6] View the KD-tree      KD-tree page (+ "Rebuild balanced tree")
  [7] Speed test            Speed test page

  Extras only the web version has:
    - "Draw KD-tree split lines": the lines the tree cuts the map with
      (vertical = longitude split, horizontal = latitude split, thicker =
      closer to the root). Best way to SEE how a KD-tree divides space.
    - "Zoom to the results" on the map.
    - Bar showing how many nodes the KD-tree examined out of all nodes.


SAFETY CHOICES (small, but worth mentioning)
--------------------------------------------
  - Listens on 127.0.0.1 only, so nobody else on the network can reach it.
  - Rejects requests whose Host / Origin is not this computer.
  - Every name coming from the CSV or a form is HTML-escaped before display.
  - Limits on request size, a time-out for idle connections.
  - The content security policy permits scripts only from this local server.
  - Handles one request at a time: fine for a demo, not for a real service.


NOTES
-----
  - Demo data with approximate coordinates. In a real emergency dial 112.
  - CSV rows must contain a known type, a nonblank name of at most 47 bytes,
    and finite coordinates within the supported Bengaluru area (latitude
    12.6 to 13.3, longitude 77.3 to 77.9). Malformed rows are skipped.
  - Saving writes a temporary file first and replaces services.csv only when
    writing and closing succeed. Failed saves leave the previous file intact.
  - Names are stored in UTF-8, up to 47 bytes; longer web names are shortened
    at a complete character. URL-encoded text is decoded before size checks.


REGRESSION CHECKS
-----------------
  With Python 3 and GCC installed, run from this folder:

    python tests/run_tests.py

  The runner compiles both C regression suites and the web server with strict
  warnings, then runs them in isolated temporary folders under tests/.build.
  It never reads or overwrites your real services.csv.

  Checks cover nearest/radius searches against brute force (including filters,
  duplicate coordinates and inserted nodes), malformed CSV and form values,
  Unicode names, exact coordinate round trips, failed-save recovery, Windows
  random-number coverage, HTTP routes, request framing and invalid ports.
  Windows / MinGW: 28,191 C assertions and 44 HTTP/startup checks passed.
  Linux/macOS runtime checks have not been rerun for these changes.
