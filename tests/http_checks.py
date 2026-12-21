"""Exercise the local web server; the caller supplies an isolated data folder."""
import csv
import http.client
from pathlib import Path
import shutil
import socket
import subprocess
import time
import urllib.parse


def run(exe, source, data):
    data = Path(data)
    shutil.copyfile(source / "style.css", data / "style.css")
    shutil.copyfile(source / "map.js", data / "map.js")
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    origin = f"http://127.0.0.1:{port}"
    checks = 0

    def check(condition, message):
        nonlocal checks
        checks += 1
        if not condition:
            raise AssertionError(message)

    def request(path="/", method="GET", fields=None):
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
        try:
            body = urllib.parse.urlencode(fields) if fields is not None else None
            headers = {"Origin": origin}
            if body is not None:
                headers["Content-Type"] = "application/x-www-form-urlencoded"
            conn.request(method, path, body=body, headers=headers)
            response = conn.getresponse()
            return response.status, dict(response.getheaders()), response.read().decode("utf-8")
        finally:
            conn.close()

    def raw(headers, body=b"", include_host=True):
        host = f"Host: 127.0.0.1:{port}\r\n" if include_host else ""
        message = f"POST /add HTTP/1.1\r\n{host}{headers}\r\n".encode() + body
        with socket.create_connection(("127.0.0.1", port), timeout=10) as conn:
            conn.sendall(message)
            response = http.client.HTTPResponse(conn)
            response.begin()
            response.read()
            return response.status

    with (data / "server.log").open("w+") as log:
        process = subprocess.Popen([str(exe), str(port)], cwd=data, stdout=log, stderr=log)
        try:
            deadline = time.monotonic() + 45
            while True:
                if process.poll() is not None:
                    log.seek(0)
                    raise RuntimeError("Server exited: " + log.read())
                try:
                    status, _, page = request()
                    break
                except OSError:
                    if time.monotonic() > deadline:
                        raise RuntimeError("Server did not start within 45 seconds")
                    time.sleep(.1)
            check(status == 200 and "Nearest 3" in page, "home page")
            check(request("/style.css")[0] == 200, "stylesheet")
            check(request("/map.js")[0] == 200, "map controls")
            _, _, hospitals = request("/?type=hospital&k=1")
            check('data-hospital="Kengeri Govt. Hospital" data-distance="1.97 km"' in hospitals,
                  "RVCE distance on nearest hospital")
            _, _, other = request("/?lat=12.9634&lon=77.5740&type=police")
            check('data-hospital="Victoria Hospital" data-distance="0.00 km"' in other,
                  "coincident hospital still inspectable outside results")
            check('data-hospital="Kengeri Govt. Hospital" data-distance="1.97 km"' not in other,
                  "hospital distance follows a change of origin")
            check(request("/tree")[0] == 200, "tree page")
            status, _, speed_page = request("/speed")
            check(status == 200, "benchmark page")
            check("Queries where answers differ</dt><dd>0</dd>" in speed_page, "benchmark matches brute force")
            check(request("/missing")[0] == 404, "missing route")
            for query in ("lat=nan", "lon=inf", "splits=+++", "k=6", "r=0", "mode=unknown", "lat=12.9%00junk", "lat=%"):
                check(request("/?" + query)[0] == 400, "invalid query: " + query)
            check(request("/?mode=radius&r=2&type=fire")[0] == 200, "radius query")

            fields = {"sname": " ,\t, ", "stype": "hospital", "slat": "12.9237", "slon": "77.4989"}
            check(request("/add", "POST", fields)[0] == 400, "empty sanitized name")
            names = [("\u3042" * 15, "\u3042" * 15), ("Clinic <A>&B", "Clinic <A>&B"), ("Z" * 47, "Z" * 47), ("\u3044" * 47, "\u3044" * 15)]
            for name, saved_name in names:
                fields["sname"] = name
                status, headers, response_body = request("/add", "POST", fields)
                check(status == 303 and "saved=1" in headers.get("Location", ""),
                      f"save service: {name!r}; status={status}; headers={headers}; body={response_body[:200]}")
                with (data / "services.csv").open(encoding="utf-8", newline="") as f:
                    check(any(row["name"] == saved_name for row in csv.DictReader(f)), "persisted complete characters")
            status, _, page = request("/?lat=12.9237&lon=77.4989&k=5")
            check(status == 200 and "Clinic &lt;A&gt;&amp;B" in page, "escaped service name")
            check("Clinic <A>&B" not in page, "no raw HTML from name")
            check(request("/rebuild", "POST", {"levels": "4"})[0] == 303, "rebuild tree")
            for headers in (
                "Content-Length: abc\r\n",
                "Content-Length: -1\r\n",
                "Content-Length: 1junk\r\n",
                "Content-Length: 0\r\nContent-Length: 1\r\n",
                "Transfer-Encoding: chunked\r\n",
            ):
                check(raw(headers) == 400, "reject invalid request framing")
            check(raw("Content-Length: 4097\r\n") == 413, "body limit")
            extra = urllib.parse.urlencode(fields).encode()
            check(raw("Content-Length: 0\r\n", extra) == 400, "ignore bytes beyond declared body")
            check(raw("Content-Length: 1\r\n", b"\x00") == 400, "reject embedded NUL")
            check(raw(f"Host: 127.0.0.1:{port}\r\nHost: other\r\nContent-Length: 0\r\n", include_host=False) == 403, "duplicate host")
            check(request()[0] == 200, "server still healthy")
        except Exception:
            log.flush()
            log.seek(0)
            print("Server log:\n" + log.read(), flush=True)
            raise
        finally:
            process.terminate()
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=10)
    for args in (["8080junk"], ["999999999999999999999"], ["8080", "extra"]):
        result = subprocess.run([str(exe), *args], cwd=data, capture_output=True, timeout=30)
        check(result.returncode == 1 and b"Usage:" in result.stderr, "invalid command-line port")
    print(f"PASS: {checks} HTTP/startup checks", flush=True)
