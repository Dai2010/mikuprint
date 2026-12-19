#!/usr/bin/env python3
"""Offline checks for the embedded print stack: URF/PWG/PCLm encoding and
libcups IPP queries/Print-Job against a local mock server (Digest auth)."""
import http.server
import os
import socket
import socketserver
import struct
import subprocess
import sys
import tempfile
import threading
import time

KPCLI = sys.argv[1] if len(sys.argv) > 1 else "build/kpcli"


TEST_IPP_PORT = 16310
TEST_RAW_PORT = 19100
TEST_LPD_PORT = 19515


def run(*args, timeout=30, **options):
    env = os.environ.copy()
    env.update(options)
    env["KP_IPP_PORT"] = str(TEST_IPP_PORT)
    env["KP_RAW_PORT"] = str(TEST_RAW_PORT)
    env["KP_LPD_PORT"] = str(TEST_LPD_PORT)
    env["KP_LPD_QUEUE"] = "duerqxesz5090"
    return subprocess.run([KPCLI, *args], capture_output=True, text=True,
                          timeout=timeout, env=env)


def ipp_val_str(v):
    return v.encode()


def ipp_val_int(v):
    return struct.pack(">i", v)


def ipp_val_enum(v):
    return struct.pack(">i", v)


def ipp_val_bool(v):
    return b"\x01" if v else b"\x00"


def ipp_val_range(lo, hi):
    return struct.pack(">ii", lo, hi)


def ipp_val_res(x, y, units=3):
    return struct.pack(">iib", x, y, units)


def ipp_attr(tag, name, *values):
    out = bytearray([tag])
    nb = name.encode()
    out += struct.pack(">H", len(nb)) + nb
    for i, v in enumerate(values):
        if i:
            out += bytes([tag]) + b"\x00\x00"
        out += struct.pack(">H", len(v)) + v
    return bytes(out)


def ipp_msg(status, reqid, attrs=b"", group=b"\x04", ver=b"\x01\x01"):
    hdr = ver + struct.pack(">H", status) + reqid
    op = b"\x01" + ipp_attr(0x47, "attributes-charset", b"utf-8") + \
         ipp_attr(0x48, "attributes-natural-language", b"en")
    return hdr + op + group + attrs + b"\x03"


def printer_attrs():
    a = b""
    a += ipp_attr(0x44, "ipp-versions-supported", b"1.1", b"2.0")
    a += ipp_attr(0x42, "printer-name", b"Mock Printer")
    a += ipp_attr(0x41, "printer-make-and-model", b"Mock Model X")
    a += ipp_attr(0x45, "printer-uuid", b"uuid:11111111-2222-3333-4444-555555555555")
    a += ipp_attr(0x23, "printer-state", ipp_val_enum(3))
    a += ipp_attr(0x22, "printer-is-accepting-jobs", ipp_val_bool(True))
    a += ipp_attr(0x41, "printer-state-message", b"Ready")
    a += ipp_attr(0x44, "printer-state-reasons", b"none")
    a += ipp_attr(0x22, "color-supported", ipp_val_bool(True))
    a += ipp_attr(0x44, "sides-supported", b"one-sided", b"two-sided-long-edge")
    a += ipp_attr(0x49, "document-format-supported",
                  b"application/pdf", b"image/pwg-raster",
                  b"application/PCLm", b"image/urf")
    a += ipp_attr(0x44, "media-supported",
                  b"iso_a4_210x297mm", b"na_letter_8.5x11in")
    a += ipp_attr(0x44, "media-default", b"iso_a4_210x297mm")
    a += ipp_attr(0x44, "media-type-supported", b"stationery", b"photographic")
    a += ipp_attr(0x44, "media-source-supported", b"auto", b"tray-1")
    a += ipp_attr(0x44, "print-color-mode-supported", b"color", b"monochrome")
    a += ipp_attr(0x23, "print-quality-supported", ipp_val_enum(3),
                  ipp_val_enum(4), ipp_val_enum(5))
    a += ipp_attr(0x32, "printer-resolution-supported",
                  ipp_val_res(300, 300), ipp_val_res(600, 600))
    a += ipp_attr(0x33, "copies-supported", ipp_val_range(1, 99))
    for margin in ("media-left-margin-supported", "media-right-margin-supported",
                   "media-top-margin-supported", "media-bottom-margin-supported"):
        a += ipp_attr(0x21, margin, ipp_val_int(0))
    return a


def print_job_response(reqid, status=0x0000, ver=b"\x01\x01"):
    attrs = ipp_attr(0x21, "job-id", ipp_val_int(1))
    attrs += ipp_attr(0x23, "job-state", ipp_val_enum(9))
    attrs += ipp_attr(0x44, "job-state-reasons", b"none")
    return ipp_msg(status, reqid, attrs, group=b"\x02", ver=ver)


class MockState:
    require_digest = True
    print_statuses = []
    requests = []
    auth_seen = 0
    print_docs = []
    chunked_probe = False
    http_fail = 0
    drop_print_response = False
    job_polls = 0
    attrs = None
    probe_errors = {}
    print_count = 0


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def _authed(self):
        auth = self.headers.get("Authorization", "")
        if auth.startswith("Digest ") and 'username="guest"' in auth:
            MockState.auth_seen += 1
            return True
        return False

    def _challenge(self):
        self.send_response(401)
        self.send_header(
            "WWW-Authenticate",
            'Digest realm="miku", nonce="mikunonce", algorithm=MD5, qop="auth"',
        )
        self.send_header("Content-Length", "0")
        self.send_header("Connection", "close")
        self.end_headers()

    def handle_expect_100(self):
        if MockState.require_digest and not self._authed():
            self._challenge()
            return False
        self.send_response_only(100)
        self.end_headers()
        return True

    def _read_body(self):
        te = self.headers.get("Transfer-Encoding", "")
        if "chunked" in te.lower():
            data = b""
            while True:
                line = self.rfile.readline().strip()
                if not line:
                    break
                n = int(line.split(b";")[0], 16)
                if n == 0:
                    self.rfile.readline()
                    break
                data += self.rfile.read(n)
                self.rfile.read(2)
            return data
        length = int(self.headers.get("Content-Length", "0"))
        data = b""
        if length:
            data = self.rfile.read(length)
        return data

    def do_POST(self):
        body = self._read_body()
        MockState.requests.append((self.path, len(body), self.headers.get("Authorization", "")))
        if MockState.require_digest and not self._authed():
            self._challenge()
            return
        if len(body) < 8:
            self.send_response(400)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        ver = body[0:2]
        reqid = body[4:8]
        opcode = struct.unpack(">H", body[2:4])[0]
        if opcode == 0x000B:  # Get-Printer-Attributes
            if self.path in MockState.probe_errors:
                self.send_response(MockState.probe_errors[self.path])
                self.send_header("Content-Length", "0")
                self.send_header("Connection", "close")
                self.end_headers()
                return
            attrs = printer_attrs() if MockState.attrs is None else MockState.attrs
            resp = ipp_msg(0x0000, reqid, attrs, group=b"\x04", ver=ver)
            self.send_response(200)
            self.send_header("Content-Type", "application/ipp")
            if MockState.chunked_probe:
                self.send_header("Transfer-Encoding", "chunked")
                self.send_header("Connection", "close")
                self.end_headers()
                mid = len(resp) // 2
                for part in (resp[:mid], resp[mid:]):
                    self.wfile.write(f"{len(part):x}\r\n".encode() + part + b"\r\n")
                self.wfile.write(b"0\r\n\r\n")
            else:
                self.send_header("Content-Length", str(len(resp)))
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(resp)
            return

        if opcode == 0x0004:  # Validate-Job
            MockState.job_polls = 0
            status = MockState.print_statuses.pop(0) if MockState.print_statuses else 0x0000
            if status == 0x0507:
                MockState.print_statuses.insert(0, 0x0000)
            resp = print_job_response(reqid, status, ver=ver)
            self.send_response(200)
            self.send_header("Content-Type", "application/ipp")
            self.send_header("Content-Length", str(len(resp)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(resp)
            return

        if opcode == 0x0002:  # Print-Job
            MockState.print_count += 1
            if MockState.http_fail:
                self.send_response(MockState.http_fail)
                self.send_header("Content-Length", "0")
                self.send_header("Connection", "close")
                self.end_headers()
                return
            if MockState.drop_print_response:
                self.close_connection = True
                return
            status = MockState.print_statuses.pop(0) if MockState.print_statuses else 0x0000
            if status == 0x0000:
                MockState.print_docs.append(body)
            resp = print_job_response(reqid, status, ver=ver)
            self.send_response(200)
            self.send_header("Content-Type", "application/ipp")
            self.send_header("Content-Length", str(len(resp)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(resp)
            return

        if opcode == 0x000A or opcode == 0x0009:  # Get-Jobs / Get-Job-Attributes
            if opcode == 0x0009:
                MockState.job_polls += 1
                jstate = 5 if MockState.job_polls <= 1 else 9
            else:
                jstate = 5
            attrs = ipp_attr(0x21, "job-id", ipp_val_int(1))
            attrs += ipp_attr(0x23, "job-state", ipp_val_enum(jstate))
            attrs += ipp_attr(0x44, "job-state-reasons", b"none")
            resp = ipp_msg(0x0000, reqid, attrs, group=b"\x02", ver=ver)
            self.send_response(200)
            self.send_header("Content-Type", "application/ipp")
            self.send_header("Content-Length", str(len(resp)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(resp)
            return

        resp = ipp_msg(0x0501, reqid, ver=ver)  # operation-not-supported
        self.send_response(200)
        self.send_header("Content-Type", "application/ipp")
        self.send_header("Content-Length", str(len(resp)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(resp)


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


class RawState:
    reply = True
    cmd = b""
    connections = []
    requests = []


class RawHandler(socketserver.BaseRequestHandler):
    def handle(self):
        RawState.connections.append(self.client_address)
        self.request.settimeout(0.5)
        data = b""
        try:
            while data.count(b"\x1b%-12345X") < 2:
                chunk = self.request.recv(4096)
                if not chunk:
                    break
                data += chunk
        except socket.timeout:
            pass
        RawState.requests.append(data)
        if RawState.reply:
            resp = (b'\x1b%-12345X@PJL INFO ID\r\n"Mock PWG Printer"\r\n'
                    b'@PJL INFO STATUS\r\nCODE=10001\r\n'
                    b'DISPLAY="Ready"\r\nONLINE=TRUE\r\n\x1b%-12345X\r\n')
            try:
                self.request.sendall(resp + RawState.cmd)
            except OSError:
                pass


class RawServer(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = True


def check_mdns_query():
    r = run("mdnsquery")
    assert r.returncode == 0, r.stdout + r.stderr
    lines = r.stdout.strip().splitlines()
    assert lines and lines[0].startswith("len="), r.stdout
    q = bytes.fromhex(lines[1])
    assert len(q) == int(lines[0][4:])
    qd = struct.unpack(">H", q[4:6])[0]
    assert qd == 7, qd
    off = 12
    names = []
    for _ in range(qd):
        labels = []
        while True:
            n = q[off]
            off += 1
            if n == 0:
                break
            labels.append(q[off:off + n].decode())
            off += n
        names.append(".".join(labels))
        qtype, qclass = struct.unpack(">HH", q[off:off + 4])
        off += 4
        assert qtype == 12, (names[-1], qtype)
        assert qclass & 0x8000, f"QU bit missing for {names[-1]}: 0x{qclass:04x}"
        assert qclass & 0x7fff == 1, qclass
    assert off == len(q), (off, len(q))
    assert "_ipp._tcp.local" in names and "_pdl-datastream._tcp.local" in names
    assert "_printer._tcp.local" in names


def check_plan():
    # IPP 631 不由该规划层处理。
    r = run("plan", "631", "PDF,URF,PWG,PCLm")
    assert r.returncode == 0, r.stdout + r.stderr
    assert "count=0" in r.stdout and "设备未声明可用格式" in r.stdout, r.stdout

    r = run("plan", "both", "PCL5,PCL6,PS,PWG,PDF")
    assert r.returncode == 0, r.stdout + r.stderr
    lines = r.stdout.strip().splitlines()
    assert lines[0] == "count=5", r.stdout
    assert lines[1] == "1 PCL5 raw", r.stdout
    assert lines[2] == "2 PCL6 raw", r.stdout
    assert lines[3] == "3 PS raw", r.stdout
    assert lines[4] == "4 PDF raw", r.stdout
    assert lines[5] == "5 PWG raw", r.stdout
    assert all(" ipp" not in ln for ln in lines[1:6]), r.stdout

    r = run("plan", "both", "PCL5,PCL6,PS,PWG", "PWG")
    assert r.returncode == 0, r.stdout + r.stderr
    lines = r.stdout.strip().splitlines()
    assert lines[1] == "1 PWG raw", r.stdout
    assert lines[2] == "2 PCL6 raw", r.stdout
    assert lines[4] == "4 PCL5 raw", r.stdout

    # 记住的格式不得越过当前声明。
    r = run("plan", "9100", "PWG", "PCL5")
    assert r.returncode == 0, r.stdout + r.stderr
    assert "count=1" in r.stdout and "1 PWG raw" in r.stdout, r.stdout

    r = run("plan", "9100", "none")
    assert r.returncode == 0 and "count=0" in r.stdout, r.stdout
    assert "设备未声明可用格式" in r.stdout, r.stdout

    # LPD 515 排在 Raw 9100 之后，作为备用通道。
    r = run("plan", "9100,lpd", "PCL5,PWG")
    assert r.returncode == 0, r.stdout + r.stderr
    lines = r.stdout.strip().splitlines()
    assert lines[0] == "count=4", r.stdout
    assert lines[1] == "1 PCL5 raw", r.stdout
    assert lines[2] == "2 PWG raw", r.stdout
    assert lines[3] == "3 PCL5 lpd", r.stdout
    assert lines[4] == "4 PWG lpd", r.stdout

    r = run("plan", "lpd", "PWG")
    assert r.returncode == 0 and "count=1" in r.stdout, r.stdout
    assert "1 PWG lpd" in r.stdout, r.stdout


def check_raw_pdl_merge(tmp):
    srv = RawServer(("127.0.0.1", TEST_RAW_PORT), RawHandler)
    th = threading.Thread(target=srv.serve_forever, daemon=True)
    th.start()
    try:
        RawState.reply = True
        RawState.connections.clear()
        RawState.requests.clear()

        r = run("probe-dev", "127.0.0.1", "9100", "image/pwg-raster")
        assert r.returncode == 0, r.stdout + r.stderr
        out = r.stdout
        assert "rc=0" in out, out
        assert "formats   : PWG" in out, out
        assert "flags     : pdf=0 pclm=0 pwg=1 urf=0 pcl5=0 pcl6=0 ps=0" in out, out

        RawState.cmd = b"CMD:PCL5E, PS ;"
        r = run("probe-dev", "127.0.0.1", "9100",
                "application/PCLm, image/urf,application/notpdf,application/pclxl-extra")
        RawState.cmd = b""
        assert "formats   : URF,PCLm,PCL5,PS" in r.stdout, r.stdout
        r = run("probe-dev", "127.0.0.1", "515", "application/vnd.hp-pclxl", "", "queue1")
        assert "usable    : LPD(515)" in r.stdout and "formats   : PCL6" in r.stdout, r.stdout
        assert "lpd-queue : queue1" in r.stdout, r.stdout
        r = run("testpage", "127.0.0.1", "pcl", "50", "raw", "duplex")
        assert r.returncode == 0, r.stdout + r.stderr
        time.sleep(0.1)
        stream = RawState.requests[-1]
        assert b"\x1bE" in stream and b"\x1b&l1S" in stream, stream[:160]
        assert stream.index(b"\x1bE") < stream.index(b"\x1b&l1S"), stream[:160]

        # 设备未声明任何格式时，不连接 9100、不发猜测作业。
        RawState.connections.clear()
        RawState.requests.clear()
        r = run("testpage", "127.0.0.1", "none", "300", "raw", timeout=20)
        assert r.returncode != 0
        assert "设备未声明可用格式" in (r.stdout + r.stderr), r.stdout + r.stderr
        time.sleep(0.1)
        assert not RawState.connections, RawState.connections
        assert not RawState.requests, RawState.requests
    finally:
        srv.shutdown()
        srv.server_close()


def check_encode(tmp):
    p = os.path.join(tmp, "u.urf")
    r = run("urfdump", p, "0", "300", "32", "16")
    assert r.returncode == 0, r.stdout + r.stderr
    data = open(p, "rb").read()
    assert data[:8] == b"UNIRAST\x00", data[:8]
    assert struct.unpack(">I", data[8:12])[0] == 1
    assert data[12] == 8 and data[13] == 0
    w, h, dpi = struct.unpack(">III", data[24:36])
    assert (w, h, dpi) == (64, 32, 600), (w, h, dpi)

    p = os.path.join(tmp, "uc.urf")
    r = run("urfdump", p, "color", "300", "32", "16")
    assert r.returncode == 0, r.stdout + r.stderr
    data = open(p, "rb").read()
    assert data[12] == 24 and data[13] == 1

    p = os.path.join(tmp, "out.pwg")
    r = run("wprintdump", p, "pwg", "0", "300", "64", "48")
    assert r.returncode == 0, r.stdout + r.stderr
    data = open(p, "rb").read()
    assert data[:4] == b"RaS2" and data[4:13] == b"PwgRaster", data[:16]
    # cups_page_header2_t follows the 4-byte sync word.
    hdr = data[4:]
    cw, ch = struct.unpack(">II", hdr[372:380])
    assert (cw, ch) == (64, 48), (cw, ch)
    # PWG RLE can compress a small synthetic page to a few dozen bytes.
    assert len(data) > 1804

    p = os.path.join(tmp, "out.pclm")
    r = run("wprintdump", p, "pclm", "color", "300", "1200", "1800", timeout=90)
    assert r.returncode == 0, r.stdout + r.stderr
    data = open(p, "rb").read()
    assert data.startswith(b"%PDF"), data[:16]
    assert len(data) > 200

    p = os.path.join(tmp, "a6.pclm")
    r = run("wprintdump", p, "pclm", "0", "300", "1240", "1748", timeout=90)
    assert r.returncode == 0, r.stdout + r.stderr
    data = open(p, "rb").read()
    assert b"/MediaBox [ 0 0 298 420 ]" in data[:20000], data[:2000]


def check_probe_paths():
    MockState.require_digest = False
    MockState.probe_errors = {"/stale": 404, "/ipp/print": 404}
    MockState.requests.clear()
    r = run("probe-dev", "127.0.0.1", "631", "application/vnd.hp-pcl", "stale")
    assert "ipp-path  : /ipp\n" in r.stdout and "pcl5=1" in r.stdout, r.stdout
    assert [x[0] for x in MockState.requests] == ["/stale", "/ipp/print", "/ipp"]
    MockState.requests.clear()
    r = run("circuit-probe", "127.0.0.1", "1500")
    assert [x[0] for x in MockState.requests] == ["/ipp/print", "/ipp", "/ipp"], r.stdout
    for code in (401, 403):
        MockState.probe_errors = {"/ipp/print": code}
        MockState.requests.clear()
        r = run("circuit-probe", "127.0.0.1", "1500")
        paths = [x[0] for x in MockState.requests]
        assert len(paths) >= 2 and set(paths) == {"/ipp/print"}, (paths, r.stdout)
    MockState.probe_errors = {}
    base = ipp_attr(0x49, "document-format-supported", b"application/pdf")
    letter = b"na_letter_8.5x11in"
    a4 = b"iso_a4_210x297mm"
    MockState.attrs = base
    r = run("probe-dev", "127.0.0.1", "631")
    assert "caps      : media=0 " in r.stdout and "media-def : \n" in r.stdout, r.stdout
    MockState.attrs = base + ipp_attr(0x44, "media-supported", letter)
    r = run("probe-dev", "127.0.0.1", "631")
    assert "media-def : na_letter_8.5x11in" in r.stdout, r.stdout
    MockState.attrs = (base + ipp_attr(0x44, "media-supported", letter, a4)
                       + ipp_attr(0x44, "media-ready", a4)
                       + ipp_attr(0x44, "media-default", letter))
    r = run("probe-dev", "127.0.0.1", "631")
    assert "media-def : na_letter_8.5x11in" in r.stdout and "media=2 " in r.stdout, r.stdout
    MockState.attrs = None
    MockState.require_digest = True


def check_delivery(tmp, pdf):
    ip = "127.0.0.1"
    MockState.attrs = printer_attrs().replace(
        ipp_attr(0x44, "ipp-versions-supported", b"1.1", b"2.0"),
        ipp_attr(0x44, "ipp-versions-supported", b"1.1"))
    r = run("print", ip, pdf, "application/pdf", "1", "probe", TMPDIR=tmp)
    MockState.attrs = None
    assert r.returncode == 0, r.stdout + r.stderr
    assert ipp_attr(0x49, "document-format", b"application/pdf") in MockState.print_docs[-1]
    MockState.print_statuses = [0, 0, 0x040A]
    r = run("print", ip, pdf, "application/pdf", "2", TMPDIR=tmp)
    assert "已提交 1 份" in r.stdout and "rc=-1" in r.stdout, r.stdout
    for status in (0x0405, 0x040A, 0x0411, 0x040B):
        MockState.print_statuses = [0, status]
        before = MockState.print_count
        r = run("print", ip, pdf, TMPDIR=tmp)
        assert r.returncode != 0 and MockState.print_count == before + 1, r.stdout
        assert ("rc=-4" in r.stdout) == (status in (0x040A, 0x0411)), r.stdout
    assert not [f for f in os.listdir(tmp) if f.startswith(("kpjob-", "kpf-", "kpp-"))]
    with RawServer((ip, TEST_RAW_PORT), RawHandler) as raw:
        threading.Thread(target=raw.serve_forever, daemon=True).start()
        try:
            RawState.requests.clear()
            RawState.connections.clear()
            for http_error in (0, 503):
                MockState.print_statuses = [0, 0x0405] if not http_error else []
                MockState.http_fail = http_error
                before = MockState.print_count
                r = run("testpage", ip, "pwg", "50", "both")
                assert r.returncode != 0 and MockState.print_count == before + 1, r.stdout
                assert not RawState.connections, RawState.connections
            MockState.http_fail = 0
            MockState.print_statuses = [0x040A]
            r = run("testpage", ip, "pwg", "50", "both")
            assert r.returncode == 0, r.stdout + r.stderr
            time.sleep(0.1)
            assert len(RawState.requests) == 1 and b"RaS2" in RawState.requests[0]
        finally:
            raw.shutdown()


def check_ipp(tmp):
    srv = Server(("127.0.0.1", TEST_IPP_PORT), Handler)
    th = threading.Thread(target=srv.serve_forever, daemon=True)
    th.start()
    try:
        MockState.require_digest = True
        MockState.print_statuses = []
        MockState.auth_seen = 0
        MockState.requests.clear()
        MockState.print_docs.clear()

        r = run("probe", "127.0.0.1", timeout=40)
        assert r.returncode == 0, r.stdout + r.stderr
        out = r.stdout
        assert "rc=0" in out, out
        assert "Mock Model X" in out, out
        assert "media     : iso_a4_210x297mm na_letter_8.5x11in" in out, out
        assert "cmode     : color monochrome" in out, out
        assert "res       : 300 600" in out, out
        assert "state     : 3 Ready" in out, out
        assert "pdf=1 pclm=1 pwg=1 urf=1" in out, out
        assert MockState.auth_seen > 0, "Digest auth was not attempted"

        MockState.chunked_probe = True
        r = run("probe", "127.0.0.1", timeout=40)
        MockState.chunked_probe = False
        assert r.returncode == 0 and "rc=0" in r.stdout, r.stdout + r.stderr

        pdf = os.path.join(tmp, "doc.pdf")
        payload = b"%PDF-1.4\n%mikuprint-mock-document\n" + b"x" * 4096
        open(pdf, "wb").write(payload)

        MockState.print_statuses = []
        r = run("print", "127.0.0.1", pdf, "application/pdf", timeout=40)
        assert r.returncode == 0, (r.stdout + r.stderr + "\n" +
                                   repr(MockState.requests))
        assert MockState.print_docs and MockState.print_docs[-1].endswith(payload), \
            "document bytes were truncated"

        # Raster path through wprint PWG encoder + libcups.
        MockState.print_docs.clear()
        r = run("testpage", "127.0.0.1", "pwg", "50", timeout=60)
        assert r.returncode == 0, r.stdout + r.stderr
        assert MockState.print_docs, "no Print-Job body"
        assert b"RaS2PwgRaster" in MockState.print_docs[-1]
        assert len(MockState.print_docs[-1]) > 1500

        # 0x0411: device rejects format; error text preserved.
        MockState.print_statuses = [0x0411]
        r = run("print", "127.0.0.1", pdf, "application/pdf", timeout=40)
        assert r.returncode != 0
        assert "设备不接受" in (r.stdout + r.stderr), r.stdout + r.stderr

        # 0x0507 busy: retried once after 2 s and succeeds.
        MockState.print_statuses = [0x0507, 0x0000]
        started = time.time()
        r = run("print", "127.0.0.1", pdf, "application/pdf", timeout=40)
        elapsed = time.time() - started
        assert r.returncode == 0, r.stdout + r.stderr
        assert elapsed >= 1.8, f"busy retry did not wait: {elapsed:.2f}s"

        # HTTP 4xx is an explicit reject, not an unknown delivery.
        MockState.http_fail = 404
        r = run("print", "127.0.0.1", pdf, "application/pdf", timeout=40)
        MockState.http_fail = 0
        assert r.returncode != 0
        assert "HTTP 404" in (r.stdout + r.stderr), r.stdout + r.stderr

        # Connection dropped after sending: -2 / no receipt, do not claim success.
        MockState.drop_print_response = True
        r = run("print", "127.0.0.1", pdf, "application/pdf", timeout=40)
        MockState.drop_print_response = False
        assert r.returncode != 0
        assert "没有回执" in (r.stdout + r.stderr), r.stdout + r.stderr

        check_probe_paths()
        check_delivery(tmp, pdf)

        # Nothing listening: no document bytes sent.
        r = run("print", "127.0.0.2", pdf, "application/pdf", timeout=20)
        assert r.returncode != 0
        assert "无法连接" in (r.stdout + r.stderr), r.stdout + r.stderr
    finally:
        srv.shutdown()
        srv.server_close()


class LpdState:
    queue = b""
    control = b""
    data = b""
    reject_queue = False
    drop_data_ack = False
    connections = 0


class LpdServer(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = True
    block_on_close = False


def _read_line(sock, buf):
    while b"\n" not in buf:
        d = sock.recv(4096)
        if not d:
            return None, buf
        buf += d
    line, rest = buf.split(b"\n", 1)
    return line, rest


def _read_exact(sock, buf, n):
    while len(buf) < n:
        d = sock.recv(4096)
        if not d:
            break
        buf += d
    return buf[:n], buf[n:]


class LpdHandler(socketserver.BaseRequestHandler):
    def handle(self):
        LpdState.connections += 1
        buf = b""
        try:
            line, buf = _read_line(self.request, buf)
            if line is None or line[:1] != b"\x02":
                return
            LpdState.queue = line[1:]
            if LpdState.reject_queue:
                self.request.sendall(b"\x01")
                return
            self.request.sendall(b"\x00")

            line, buf = _read_line(self.request, buf)
            if line is None or line[:1] != b"\x02":
                return
            parts = line[1:].split(b" ", 1)
            if len(parts) != 2 or not parts[0].isdigit():
                return
            n = int(parts[0])
            self.request.sendall(b"\x00")
            ctrl, buf = _read_exact(self.request, buf, n)
            LpdState.control = ctrl
            self.request.sendall(b"\x00")

            line, buf = _read_line(self.request, buf)
            if line is None or line[:1] != b"\x03":
                return
            parts = line[1:].split(b" ", 1)
            if len(parts) != 2 or not parts[0].isdigit():
                return
            n = int(parts[0])
            self.request.sendall(b"\x00")
            data, buf = _read_exact(self.request, buf, n)
            LpdState.data = data
            if not LpdState.drop_data_ack:
                self.request.sendall(b"\x00")
        except OSError:
            pass


def check_lpd(tmp):
    srv = LpdServer(("127.0.0.1", TEST_LPD_PORT), LpdHandler)
    th = threading.Thread(target=srv.serve_forever, daemon=True)
    th.start()
    try:
        LpdState.queue = b""
        LpdState.control = b""
        LpdState.data = b""
        LpdState.reject_queue = False
        LpdState.drop_data_ack = False
        LpdState.connections = 0

        payload = b"HELLO-LPD-TEST\n"
        p = os.path.join(tmp, "lpd.bin")
        open(p, "wb").write(payload)
        r = run("lpd-send", "127.0.0.1", "duerqxesz5090", p, timeout=20)
        assert r.returncode == 0, r.stdout + r.stderr
        assert LpdState.queue == b"duerqxesz5090", LpdState.queue
        ctrl = LpdState.control.decode()
        assert "Hmikuprint\n" in ctrl and "Pmikuprint\n" in ctrl, ctrl
        assert "ldfA001mikuprint\n" in ctrl and "UdfA001mikuprint\n" in ctrl, ctrl
        assert LpdState.data == payload, LpdState.data

        LpdState.reject_queue = True
        r = run("lpd-send", "127.0.0.1", "duerqxesz5090", p, timeout=20)
        LpdState.reject_queue = False
        assert r.returncode != 0
        assert "队列被拒绝" in (r.stdout + r.stderr), r.stdout + r.stderr

        LpdState.drop_data_ack = True
        r = run("lpd-send", "127.0.0.1", "duerqxesz5090", p, timeout=20)
        LpdState.drop_data_ack = False
        assert r.returncode != 0
        assert "没有回执" in (r.stdout + r.stderr), r.stdout + r.stderr

        # 光栅路径的 LPD 备用通道：PWG 编码后按 LPD 队列投递。
        LpdState.data = b""
        r = run("testpage", "127.0.0.1", "pwg", "50", "lpd", timeout=30)
        assert r.returncode == 0, r.stdout + r.stderr
        assert LpdState.data[:4] == b"RaS2", LpdState.data[:16]
        assert b"PwgRaster" in LpdState.data[:32], LpdState.data[:32]
    finally:
        srv.shutdown()
        srv.server_close()


class HangState:
    connections = 0


class HangServer(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = True
    block_on_close = False


class HangHandler(socketserver.BaseRequestHandler):
    def handle(self):
        HangState.connections += 1
        try:
            self.request.settimeout(2)
            self.request.recv(4096)
            time.sleep(2.5)
        except OSError:
            pass


def check_circuit():
    srv = HangServer(("127.0.0.1", TEST_IPP_PORT), HangHandler)
    th = threading.Thread(target=srv.serve_forever, daemon=True)
    th.start()
    try:
        HangState.connections = 0
        r = run("circuit-probe", "127.0.0.1", "300", timeout=15)
        assert r.returncode == 0, r.stdout + r.stderr
        vals = dict(x.split("=") for x in r.stdout.strip().split())
        assert int(vals["first"]) < 0 and int(vals["second"]) < 0, r.stdout
        assert int(vals["first_ms"]) >= 200, r.stdout
        assert int(vals["second_ms"]) < 150, r.stdout
        assert HangState.connections == 1, (
            f"circuit breaker did not skip second probe: {HangState.connections}")
    finally:
        srv.shutdown()
        srv.server_close()


def port_free(port):
    try:
        with socket.socket() as s:
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            s.bind(("127.0.0.1", port))
        return True
    except OSError as e:
        print(f"SKIP tests on port {port}: {e}")
        return False


def main():
    with tempfile.TemporaryDirectory() as tmp:
        check_encode(tmp)
        check_mdns_query()
        check_plan()
        if port_free(TEST_RAW_PORT):
            check_raw_pdl_merge(tmp)
        if port_free(TEST_LPD_PORT):
            check_lpd(tmp)
        if port_free(TEST_IPP_PORT):
            check_ipp(tmp)
            check_circuit()
    print("test_core: OK")


if __name__ == "__main__":
    main()
