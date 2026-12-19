#!/usr/bin/env python3
"""Offline regression tests for preview-vs-print sizing, media selection,
multi-page duplex jobs, PDF passthrough scaling, and PCL5 paper codes."""

import ctypes
import http.server
import os
import socket
import struct
import sys
import threading
import time


def ipp_attr(tag, name, value):
    nb = name.encode("ascii")
    return bytes([tag]) + struct.pack(">H", len(nb)) + nb + struct.pack(">H", len(value)) + value


def ipp_int(tag, name, val):
    return ipp_attr(tag, name, struct.pack(">i", val))


def ipp_res(name, xdpi, ydpi, unit=3):
    return ipp_attr(0x32, name, struct.pack(">iiB", xdpi, ydpi, unit))


def build_ipp_response(req_id, status_code, attrs_bytes):
    # IPP 2.0 response
    body = struct.pack(">BBHI", 2, 0, status_code, req_id)
    body += b"\x01"  # operation-attributes-tag
    body += ipp_attr(0x47, "attributes-charset", b"utf-8")
    body += ipp_attr(0x48, "attributes-natural-language", b"en")
    body += attrs_bytes
    body += b"\x03"  # end-of-attributes-tag
    return body


def parse_ipp_req_header(data):
    if len(data) < 8:
        return 0, 0
    _, _, op_id, req_id = struct.unpack(">BBHI", data[:8])
    return op_id, req_id


class MockIppServer:
    def __init__(self, resolutions=(600,), formats=(b"image/pwg-raster",),
                 media_supported=(b"iso_a4_210x297mm",), duplex=True,
                 reject_mime=None):
        self.resolutions = resolutions
        self.formats = formats
        self.media_supported = media_supported
        self.duplex = duplex
        self.reject_mime = reject_mime
        self.attempted_mimes = []
        self.requests = []
        self.documents = []
        self.server = None
        self.thread = None
        self.port = 0

    def start(self):
        parent = self

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, fmt, *args):
                pass

            def do_POST(self):
                if self.headers.get("Transfer-Encoding", "").lower() == "chunked":
                    buf = bytearray()
                    while True:
                        line = self.rfile.readline()
                        if not line:
                            break
                        sz = int(line.strip().split(b";")[0], 16)
                        if sz == 0:
                            self.rfile.readline()
                            break
                        buf.extend(self.rfile.read(sz))
                        self.rfile.readline()
                    data = bytes(buf)
                else:
                    cl = int(self.headers.get("Content-Length", "0"))
                    data = self.rfile.read(cl)

                op_id, req_id = parse_ipp_req_header(data)
                parent.requests.append((op_id, data))

                if op_id == 0x000B:  # Get-Printer-Attributes
                    attrs = bytearray()
                    attrs += b"\x04"  # printer-attributes-tag
                    attrs += ipp_attr(0x41, "printer-name", b"MockPrinter")
                    attrs += ipp_attr(0x41, "printer-make-and-model", b"Mock 600DPI")
                    attrs += ipp_attr(0x45, "printer-uuid", f"urn:uuid:mock-printer-{parent.port}".encode())
                    attrs += ipp_int(0x23, "printer-state", 3)
                    attrs += ipp_attr(0x44, "printer-state-reasons", b"none")
                    attrs += ipp_attr(0x22, "printer-is-accepting-jobs", b"\x01")
                    attrs += ipp_attr(0x44, "ipp-versions-supported", b"1.1")
                    attrs += ipp_attr(0x44, "", b"2.0")
                    attrs += ipp_attr(0x44, "color-supported", b"\x01")
                    for idx, fmt in enumerate(parent.formats):
                        attrs += ipp_attr(0x49, "document-format-supported" if idx == 0 else "", fmt)
                    attrs += ipp_attr(0x49, "document-format-default", parent.formats[0])
                    for idx, r in enumerate(parent.resolutions):
                        attrs += ipp_res("printer-resolution-supported" if idx == 0 else "", r, r)
                    attrs += ipp_res("printer-resolution-default", parent.resolutions[0], parent.resolutions[0])
                    if parent.media_supported:
                        for idx, m in enumerate(parent.media_supported):
                            attrs += ipp_attr(0x44, "media-supported" if idx == 0 else "", m)
                        attrs += ipp_attr(0x44, "media-default", parent.media_supported[0])
                    if parent.duplex:
                        attrs += ipp_attr(0x44, "sides-supported", b"one-sided")
                        attrs += ipp_attr(0x44, "", b"two-sided-long-edge")
                    else:
                        attrs += ipp_attr(0x44, "sides-supported", b"one-sided")
                    attrs += ipp_attr(0x44, "print-scaling-supported", b"fit")
                    attrs += ipp_attr(0x44, "", b"none")
                    attrs += ipp_attr(0x44, "", b"fill")
                    attrs += ipp_int(0x21, "media-top-margin-supported", 423)
                    attrs += ipp_int(0x21, "media-bottom-margin-supported", 423)
                    attrs += ipp_int(0x21, "media-left-margin-supported", 423)
                    attrs += ipp_int(0x21, "media-right-margin-supported", 423)
                    resp = build_ipp_response(req_id, 0x0000, bytes(attrs))
                elif op_id in (0x0005, 0x0002, 0x0006):  # Create-Job / Print-Job / Send-Document
                    for m in (b"application/PCLm", b"image/pwg-raster", b"image/urf", b"application/pdf"):
                        if m in data:
                            parent.attempted_mimes.append(m)
                            break
                    if parent.reject_mime and parent.reject_mime in data:
                        resp = build_ipp_response(req_id, 0x040A, b"")
                        self.send_response(200)
                        self.send_header("Content-Type", "application/ipp")
                        self.send_header("Content-Length", str(len(resp)))
                        self.send_header("Connection", "close")
                        self.end_headers()
                        self.wfile.write(resp)
                        return
                    # Extract payload after end-of-attributes (0x03)
                    # Note: find 0x03 marker after attributes
                    if op_id in (0x0002, 0x0006):
                        parent.documents.append(data)
                    attrs = bytearray()
                    attrs += b"\x02"  # job-attributes-tag
                    attrs += ipp_int(0x21, "job-id", 42)
                    attrs += ipp_attr(0x45, "job-uri", f"ipp://127.0.0.1:{parent.port}/jobs/42".encode())
                    attrs += ipp_int(0x23, "job-state", 9)  # completed
                    resp = build_ipp_response(req_id, 0x0000, bytes(attrs))
                elif op_id == 0x000A:  # Get-Jobs
                    attrs = bytearray()
                    attrs += b"\x02"
                    attrs += ipp_int(0x21, "job-id", 42)
                    attrs += ipp_int(0x23, "job-state", 9)
                    resp = build_ipp_response(req_id, 0x0000, bytes(attrs))
                elif op_id == 0x0009:  # Get-Job-Attributes
                    attrs = bytearray()
                    attrs += b"\x02"
                    attrs += ipp_int(0x21, "job-id", 42)
                    attrs += ipp_int(0x23, "job-state", 9)
                    resp = build_ipp_response(req_id, 0x0000, bytes(attrs))
                else:
                    resp = build_ipp_response(req_id, 0x0000, b"")

                self.send_response(200)
                self.send_header("Content-Type", "application/ipp")
                self.send_header("Content-Length", str(len(resp)))
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(resp)

        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.port = self.server.server_address[1]
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def stop(self):
        if self.server:
            self.server.shutdown()
            self.server.server_close()


class MockRawServer:
    def __init__(self):
        self.received = []
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 0))
        self.port = self.sock.getsockname()[1]
        self.sock.listen(4)
        self.running = True
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def _run(self):
        self.sock.settimeout(0.2)
        while self.running:
            try:
                conn, _ = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            chunks = []
            while True:
                d = conn.recv(65536)
                if not d:
                    break
                chunks.append(d)
            conn.close()
            self.received.append(b"".join(chunks))

    def stop(self):
        self.running = False
        self.sock.close()


def make_test_rgba(w, h):
    """White background with black 20px border around the entire image."""
    b = min(20, w // 4, h // 4)
    black_row = b"\x00\x00\x00\xff" * w
    mid_row = (b"\x00\x00\x00\xff" * b) + (b"\xff" * ((w - 2 * b) * 4)) + (b"\x00\x00\x00\xff" * b)
    buf = bytearray(black_row * b + mid_row * (h - 2 * b) + black_row * b)
    return (ctypes.c_uint8 * len(buf)).from_buffer(buf)


def parse_pwg_headers(payload):
    """Find RaS2 and return list of (hw_res_x, hw_res_y, width, height) tuples."""
    idx = payload.find(b"RaS2")
    assert idx >= 0, "No RaS2 magic found in PWG stream"
    pos = idx + 4
    headers = []
    while True:
        hdr_pos = payload.find(b"PwgRaster", pos)
        if hdr_pos < 0 or hdr_pos + 1796 > len(payload):
            break
        hdr = payload[hdr_pos:hdr_pos + 1796]
        rx, ry = struct.unpack(">II", hdr[276:284])
        w, h = struct.unpack(">II", hdr[372:380])
        headers.append((rx, ry, w, h))
        pos = hdr_pos + 1796
    return headers


def main():
    lib_path = sys.argv[1] if len(sys.argv) > 1 else "build/libmikuprint.so"
    lib = ctypes.CDLL(lib_path)

    lib.kp_probe_ipp.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_void_p]
    lib.kp_probe_ipp.restype = ctypes.c_int

    lib.kp_print_rgba_ex.argtypes = [
        ctypes.c_char_p, ctypes.c_uint8, ctypes.c_uint32,
        ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int,
        ctypes.c_int, ctypes.c_int, ctypes.c_int,
        ctypes.c_char_p, ctypes.c_int, ctypes.c_int,
        ctypes.c_char_p, ctypes.c_size_t,
    ]
    lib.kp_print_rgba_ex.restype = ctypes.c_int

    lib.kp_print_pages_ex.argtypes = [
        ctypes.c_char_p, ctypes.c_uint8, ctypes.c_uint32,
        ctypes.POINTER(ctypes.c_void_p), ctypes.c_int,
        ctypes.c_int, ctypes.c_int, ctypes.c_int,
        ctypes.c_int, ctypes.c_int, ctypes.c_int,
        ctypes.c_char_p, ctypes.c_int, ctypes.c_int,
        ctypes.c_char_p, ctypes.c_size_t,
    ]
    lib.kp_print_pages_ex.restype = ctypes.c_int

    lib.kp_print_document_ex.argtypes = [
        ctypes.c_char_p, ctypes.c_char_p,
        ctypes.c_void_p, ctypes.c_size_t,
        ctypes.c_int, ctypes.c_int,
        ctypes.c_char_p, ctypes.c_int, ctypes.c_int,
        ctypes.c_char_p, ctypes.c_size_t,
    ]
    lib.kp_print_document_ex.restype = ctypes.c_int

    KP_PORT_IPP_631 = 1 << 0
    KP_PORT_RAW_9100 = 1 << 1
    KP_FMT_URF = 1 << 0
    KP_FMT_PWG = 1 << 1
    KP_FMT_PCL5 = 1 << 5

    # ---- Test 1: 300 dpi RGBA sent to 600-dpi-only IPP printer ----
    srv = MockIppServer(resolutions=(600,), formats=(b"image/pwg-raster",),
                        media_supported=(b"iso_a4_210x297mm",))
    srv.start()
    try:
        os.environ["KP_IPP_PORT"] = str(srv.port)
        prof_buf = ctypes.create_string_buffer(8192)
        rc = lib.kp_probe_ipp(b"127.0.0.1", 3000, prof_buf)
        assert rc == 0, f"kp_probe_ipp failed: {rc}"

        # 300 dpi A4: 2480 x 3508
        rgba = make_test_rgba(2480, 3508)
        err = ctypes.create_string_buffer(256)
        rc = lib.kp_print_rgba_ex(
            b"127.0.0.1", KP_PORT_IPP_631, KP_FMT_PWG,
            rgba, 2480, 3508, 300,
            1, 0, 0,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 1 print failed: {err.value.decode()}"
        assert len(srv.documents) == 1
        hdrs = parse_pwg_headers(srv.documents[0])
        assert len(hdrs) == 1
        rx, ry, pw, ph = hdrs[0]
        print(f"Test 1 (300->600dpi): PWG {pw}x{ph} @{rx}x{ry}dpi")
        assert rx == 600 and ry == 600, f"Expected 600dpi, got {rx}x{ry}"
        # Full A4 at 600 dpi is ~4960x7016 (minus margins ~4760x6816), NOT 2480x3508!
        assert pw >= 4700 and ph >= 6700, f"Expected full 600dpi A4 canvas, got {pw}x{ph}"
    finally:
        srv.stop()

    # ---- Test 2: Explicit na_letter_8.5x11in with EMPTY media-supported ----
    srv = MockIppServer(resolutions=(300,), formats=(b"image/pwg-raster",),
                        media_supported=())
    srv.start()
    try:
        os.environ["KP_IPP_PORT"] = str(srv.port)
        prof_buf = ctypes.create_string_buffer(8192)
        assert lib.kp_probe_ipp(b"127.0.0.1", 3000, prof_buf) == 0

        rgba = make_test_rgba(2550, 3300)
        err = ctypes.create_string_buffer(256)
        rc = lib.kp_print_rgba_ex(
            b"127.0.0.1", KP_PORT_IPP_631, KP_FMT_PWG,
            rgba, 2550, 3300, 300,
            1, 0, 0,
            b"na_letter_8.5x11in", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 2 print failed: {err.value.decode()}"
        create_reqs = [d for op, d in srv.requests if op in (0x0005, 0x0002)]
        assert create_reqs, "No Create-Job/Print-Job request captured"
        letter_x = struct.pack(">i", 21590)
        letter_y = struct.pack(">i", 27940)
        has_letter = (b"na_letter_8.5x11in" in create_reqs[0]) or (letter_x in create_reqs[0] and letter_y in create_reqs[0])
        assert has_letter, f"Expected Letter media/media-col in IPP job"
        hdrs = parse_pwg_headers(srv.documents[0])
        assert len(hdrs) == 1
        _, _, pw, ph = hdrs[0]
        assert pw == 2550 and ph == 3300, f"Expected Letter 2550x3300 PWG, got {pw}x{ph}"
        print("Test 2 (explicit Letter with empty media-supported): OK")
    finally:
        srv.stop()

    # ---- Test 3: Multi-page duplex job in single IPP job ----
    srv = MockIppServer(resolutions=(300,), formats=(b"image/pwg-raster",),
                        media_supported=(b"iso_a4_210x297mm",), duplex=True)
    srv.start()
    try:
        os.environ["KP_IPP_PORT"] = str(srv.port)
        prof_buf = ctypes.create_string_buffer(8192)
        assert lib.kp_probe_ipp(b"127.0.0.1", 3000, prof_buf) == 0

        p1 = make_test_rgba(2480, 3508)
        p2 = make_test_rgba(2480, 3508)
        arr = (ctypes.c_void_p * 2)(ctypes.addressof(p1), ctypes.addressof(p2))
        err = ctypes.create_string_buffer(256)
        rc = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_IPP_631, KP_FMT_PWG,
            arr, 2, 2480, 3508, 300,
            1, 1, 0,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 3 print failed: {err.value.decode()}"
        create_reqs = [d for op, d in srv.requests if op in (0x0005, 0x0002)]
        assert len(create_reqs) == 1, f"Expected 1 IPP job, got {len(create_reqs)}"
        assert b"two-sided-long-edge" in create_reqs[0], "Missing duplex sides attribute"
        hdrs = parse_pwg_headers(srv.documents[0])
        assert len(hdrs) == 2, f"Expected 2 PWG pages in single job, got {len(hdrs)}"
        print(f"Test 3 (multi-page duplex single IPP job): OK ({len(hdrs)} pages)")
    finally:
        srv.stop()

    # ---- Test 4: PDF passthrough with media & scale_mode=ACTUAL (none) ----
    srv = MockIppServer(resolutions=(300,), formats=(b"application/pdf",),
                        media_supported=(b"iso_a5_148x210mm", b"iso_a4_210x297mm"))
    srv.start()
    try:
        os.environ["KP_IPP_PORT"] = str(srv.port)
        prof_buf = ctypes.create_string_buffer(8192)
        assert lib.kp_probe_ipp(b"127.0.0.1", 3000, prof_buf) == 0

        fake_pdf = b"%PDF-1.4\n%%EOF\n"
        err = ctypes.create_string_buffer(256)
        rc = lib.kp_print_document_ex(
            b"127.0.0.1", b"application/pdf",
            fake_pdf, len(fake_pdf),
            1, 0,
            b"iso_a5_148x210mm", 1, 0,  # KP_SCALE_ACTUAL = 1 -> print-scaling=none
            err, len(err),
        )
        assert rc == 0, f"Test 4 PDF passthrough failed: {err.value.decode()}"
        create_reqs = [d for op, d in srv.requests if op in (0x0005, 0x0002)]
        assert create_reqs
        a5_x = struct.pack(">i", 14800)
        a5_y = struct.pack(">i", 21000)
        has_a5 = (b"iso_a5_148x210mm" in create_reqs[0]) or (a5_x in create_reqs[0] and a5_y in create_reqs[0])
        assert has_a5, "Missing explicit A5 media/media-col in PDF passthrough"
        assert b"print-scaling" in create_reqs[0] and b"none" in create_reqs[0], \
            "Missing print-scaling=none in PDF passthrough"
        print("Test 4 (PDF passthrough explicit media + print-scaling): OK")
    finally:
        srv.stop()

    # ---- Test 5: PCL5 paper size, origin reset, and multi-page duplex over Raw 9100 ----
    raw = MockRawServer()
    try:
        os.environ["KP_RAW_PORT"] = str(raw.port)
        p1 = make_test_rgba(255, 330)
        p2 = make_test_rgba(255, 330)
        arr = (ctypes.c_void_p * 2)(ctypes.addressof(p1), ctypes.addressof(p2))
        err = ctypes.create_string_buffer(256)
        rc = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_RAW_9100, KP_FMT_PCL5,
            arr, 2, 255, 330, 300,
            1, 1, 0,
            b"na_letter_8.5x11in", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 5 PCL5 failed: {err.value.decode()}"
        time.sleep(0.1)
        assert len(raw.received) == 1
        stream = raw.received[0]
        assert b"\x1b&l2A" in stream, "Expected PCL5 Letter paper code ESC&l2A"
        assert b"\x1b&l26A" not in stream, "Found hardcoded A4 ESC&l26A!"
        assert b"\x1b&l0o0l0E" in stream, "Missing MuPDF PCL5 margin/perf-skip reset"
        assert b"\x1b*p0x0Y" in stream, "Missing cursor origin reset"
        assert b"\x1b&l1S" in stream, "Missing PCL5 duplex command"
        assert b"\x1b*t300R" in stream, "Missing PCL5 300 DPI command"
        ff_count = stream.count(b"\x0c")
        assert ff_count == 2, f"Expected 2 form feeds, got {ff_count}"
        assert stream.count(b"\x1bE") == 1, "Expected single ESC E at job start"
        print("Test 5 (PCL5 Letter code + origin + 2-page duplex): OK")
    finally:
        raw.stop()

    # ---- Test 6: multi-page URF over IPP has one UNIRAST header ----
    srv = MockIppServer(resolutions=(600,), formats=(b"image/urf",),
                        media_supported=(b"iso_a4_210x297mm",), duplex=True)
    srv.start()
    try:
        os.environ["KP_IPP_PORT"] = str(srv.port)
        prof_buf = ctypes.create_string_buffer(8192)
        assert lib.kp_probe_ipp(b"127.0.0.1", 3000, prof_buf) == 0
        p1 = make_test_rgba(2480, 3508)
        p2 = make_test_rgba(2480, 3508)
        arr = (ctypes.c_void_p * 2)(ctypes.addressof(p1), ctypes.addressof(p2))
        err = ctypes.create_string_buffer(256)
        rc = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_IPP_631, KP_FMT_URF,
            arr, 2, 2480, 3508, 300,
            1, 1, 0,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 6 IPP URF failed: {err.value.decode()}"
        doc = srv.documents[0]
        assert doc.count(b"UNIRAST") == 1, \
            f"Expected 1 UNIRAST header, got {doc.count(b'UNIRAST')}"
        idx = doc.find(b"UNIRAST")
        assert idx >= 0 and struct.unpack(">I", doc[idx + 8:idx + 12])[0] == 2, \
            "Expected 2 URF pages"
        assert doc[idx + 12 + 2] == 3, f"Expected URF long-edge duplex=3, got {doc[idx + 12 + 2]}"
        print("Test 6 (multi-page URF IPP single header + duplex): OK")
    finally:
        srv.stop()

    # ---- Test 7: multi-page raw URF keeps duplex flag and single header ----
    raw = MockRawServer()
    try:
        os.environ["KP_RAW_PORT"] = str(raw.port)
        p1 = make_test_rgba(2480, 3508)
        p2 = make_test_rgba(2480, 3508)
        arr = (ctypes.c_void_p * 2)(ctypes.addressof(p1), ctypes.addressof(p2))
        err = ctypes.create_string_buffer(256)
        rc = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_RAW_9100, KP_FMT_URF,
            arr, 2, 2480, 3508, 300,
            1, 1, 0,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 7 raw URF failed: {err.value.decode()}"
        time.sleep(0.1)
        assert len(raw.received) == 1
        stream = raw.received[0]
        assert stream.count(b"UNIRAST") == 1, "Duplicate UNIRAST headers in raw URF"
        idx = stream.find(b"UNIRAST")
        assert struct.unpack(">I", stream[idx + 8:idx + 12])[0] == 2
        assert stream[idx + 12 + 2] == 3, f"Expected raw URF long-edge duplex=3, got {stream[idx + 12 + 2]}"
        print("Test 7 (multi-page URF raw single header + duplex): OK")
    finally:
        raw.stop()


    # ---- Test 8: simplex raw URF writes duplex byte = 1 (one-sided) ----
    raw = MockRawServer()
    try:
        os.environ["KP_RAW_PORT"] = str(raw.port)
        p1 = make_test_rgba(248, 350)
        arr = (ctypes.c_void_p * 1)(ctypes.addressof(p1))
        err = ctypes.create_string_buffer(256)
        rc = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_RAW_9100, KP_FMT_URF,
            arr, 1, 248, 350, 300,
            1, 0, 0,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 8 simplex URF failed: {err.value.decode()}"
        time.sleep(0.1)
        stream = raw.received[0]
        idx = stream.find(b"UNIRAST")
        assert idx >= 0 and stream[idx + 12 + 2] == 1, \
            f"Expected URF simplex=1, got {stream[idx + 12 + 2]}"
        print("Test 8 (simplex URF duplex byte = 1): OK")
    finally:
        raw.stop()

    # ---- Test 9: IPP early HTTP 200 + 0x040A rejection falls back to Raw 9100 ----
    class EarlyRejectIppServer:
        def __init__(self, http_code=200, ipp_status=0x040A):
            self.http_code = http_code
            self.ipp_status = ipp_status
            self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            self.sock.bind(("127.0.0.1", 0))
            self.port = self.sock.getsockname()[1]
            self.sock.listen(8)
            self._stop = False
            self._t = threading.Thread(target=self._serve, daemon=True)

        def start(self):
            self._t.start()

        def stop(self):
            self._stop = True
            try:
                self.sock.close()
            except OSError:
                pass

        def _serve(self):
            while not self._stop:
                try:
                    conn, _ = self.sock.accept()
                except OSError:
                    break
                threading.Thread(target=self._handle, args=(conn,), daemon=True).start()

        def _handle(self, conn):
            try:
                conn.settimeout(2.0)
                buf = b""
                while b"\r\n\r\n" not in buf:
                    chunk = conn.recv(4096)
                    if not chunk:
                        return
                    buf += chunk
                hdr, rest = buf.split(b"\r\n\r\n", 1)
                hdr_low = hdr.lower()
                is_chunked = b"transfer-encoding: chunked" in hdr_low
                clen = 0
                for line in hdr.split(b"\r\n"):
                    if line.lower().startswith(b"content-length:"):
                        clen = int(line.split(b":", 1)[1].strip())
                if is_chunked:
                    # Wait for first chunk (IPP header) without sending 100-Continue if testing early reject
                    if b"expect: 100-continue" in hdr_low and self.http_code == 200:
                        # Peek/wait briefly; cupsSendRequest waits ~1s then sends IPP header chunk
                        while b"\r\n" not in rest:
                            c = conn.recv(4096)
                            if not c:
                                break
                            rest += c
                    body = rest.split(b"\r\n", 1)[1] if b"\r\n" in rest else rest
                else:
                    while len(rest) < clen:
                        c = conn.recv(4096)
                        if not c:
                            break
                        rest += c
                    body = rest
                op = struct.unpack(">H", body[2:4])[0] if len(body) >= 4 else 0
                req_id = struct.unpack(">I", body[4:8])[0] if len(body) >= 8 else 1
                if op == 0x000B:
                    # Get-Printer-Attributes -> report idle
                    ipp_body = struct.pack(">BBHI", 2, 0, 0x0000, req_id) + b"\x01" + \
                        b"\x47\x00\x12attributes-charset\x00\x05utf-8" + \
                        b"\x48\x00\x1battributes-natural-language\x00\x05en-us" + \
                        b"\x04\x23\x00\x0dprinter-state\x00\x04" + struct.pack(">i", 3) + \
                        b"\x44\x00\x15printer-state-reasons\x00\x04none\x03"
                    resp = (
                        f"HTTP/1.1 200 OK\r\nContent-Type: application/ipp\r\n"
                        f"Content-Length: {len(ipp_body)}\r\nConnection: close\r\n\r\n"
                    ).encode() + ipp_body
                    conn.sendall(resp)
                    return
                if self.http_code != 200:
                    conn.sendall(
                        f"HTTP/1.1 {self.http_code} Error\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".encode()
                    )
                    return
                ipp_body = struct.pack(">BBHI", 2, 0, self.ipp_status, req_id) + b"\x01" + \
                    b"\x47\x00\x12attributes-charset\x00\x05utf-8" + \
                    b"\x48\x00\x1battributes-natural-language\x00\x05en-us" + b"\x03"
                resp = (
                    f"HTTP/1.1 200 OK\r\nContent-Type: application/ipp\r\n"
                    f"Content-Length: {len(ipp_body)}\r\nConnection: close\r\n\r\n"
                ).encode() + ipp_body
                conn.sendall(resp)
            except OSError:
                pass
            finally:
                conn.close()

    early_srv = EarlyRejectIppServer(http_code=200, ipp_status=0x040A)
    raw = MockRawServer()
    early_srv.start()
    try:
        os.environ["KP_IPP_PORT"] = str(early_srv.port)
        os.environ["KP_RAW_PORT"] = str(raw.port)
        p1 = make_test_rgba(248, 350)
        arr = (ctypes.c_void_p * 1)(ctypes.addressof(p1))
        err = ctypes.create_string_buffer(256)
        rc = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_IPP_631 | KP_PORT_RAW_9100, KP_FMT_URF | KP_FMT_PCL5,
            arr, 1, 248, 350, 300,
            1, 0, 0,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 9 early 0x040A fallback failed: {err.value.decode()}"
        time.sleep(0.1)
        assert len(raw.received) == 1, "Expected fallback to Raw 9100 on early 0x040A"
        print("Test 9 (IPP early HTTP 200 + 0x040A fallback to 9100): OK")
    finally:
        early_srv.stop()
        raw.stop()

    # ---- Test 10: IPP pre-job HTTP 404 (data_started=0) falls back to Raw 9100 ----
    http404_srv = EarlyRejectIppServer(http_code=404)
    raw = MockRawServer()
    http404_srv.start()
    try:
        os.environ["KP_IPP_PORT"] = str(http404_srv.port)
        os.environ["KP_RAW_PORT"] = str(raw.port)
        p1 = make_test_rgba(248, 350)
        arr = (ctypes.c_void_p * 1)(ctypes.addressof(p1))
        err = ctypes.create_string_buffer(256)
        rc = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_IPP_631 | KP_PORT_RAW_9100, KP_FMT_URF | KP_FMT_PCL5,
            arr, 1, 248, 350, 300,
            1, 0, 0,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 10 HTTP 404 fallback failed: {err.value.decode()}"
        time.sleep(0.1)
        assert len(raw.received) == 1, "Expected fallback to Raw 9100 on pre-job HTTP 404"
        print("Test 10 (IPP pre-job HTTP 404 fallback to 9100): OK")
    finally:
        http404_srv.stop()
        raw.stop()


    KP_FMT_PCLM = 1 << 2
    KP_FMT_PDF = 1 << 3

    # ---- Test 11 (W4): IPP multi-format fallback (PCLm 0x040A -> URF) + quirk cache ----
    q_srv = MockIppServer(
        resolutions=(300,),
        formats=(b"application/PCLm", b"image/urf"),
        media_supported=(b"iso_a4_210x297mm",),
        reject_mime=b"application/PCLm",
    )
    q_srv.start()
    try:
        os.environ["KP_IPP_PORT"] = str(q_srv.port)
        prof_buf = ctypes.create_string_buffer(8192)
        assert lib.kp_probe_ipp(b"127.0.0.1", 3000, prof_buf) == 0
        p1 = make_test_rgba(248, 350)
        arr = (ctypes.c_void_p * 1)(ctypes.addressof(p1))
        err = ctypes.create_string_buffer(256)
        # Job 1: tries PCLm (rejected 0x040A), falls back to URF inside IPP
        rc = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_IPP_631, KP_FMT_PCLM | KP_FMT_URF,
            arr, 1, 248, 350, 300,
            1, 0, 0,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 11 job 1 fallback failed: {err.value.decode()}"
        assert b"application/PCLm" in q_srv.attempted_mimes, f"Expected PCLm first: {q_srv.attempted_mimes}"
        assert b"image/urf" in q_srv.attempted_mimes, f"Expected URF fallback: {q_srv.attempted_mimes}"
        # Job 2: quirk cache should skip PCLm completely!
        q_srv.attempted_mimes.clear()
        rc2 = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_IPP_631, KP_FMT_PCLM | KP_FMT_URF,
            arr, 1, 248, 350, 300,
            1, 0, 0,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc2 == 0, f"Test 11 job 2 quirk-cached failed: {err.value.decode()}"
        assert b"application/PCLm" not in q_srv.attempted_mimes, f"Quirk cache did not skip PCLm: {q_srv.attempted_mimes}"
        assert b"image/urf" in q_srv.attempted_mimes
        print("Test 11 (W4 IPP multi-format fallback + quirk cache): OK")
    finally:
        q_srv.stop()

    # ---- Test 12 (W5): PDF-only IPP printer rescue (RGBA pages -> MuPDF PDF -> wprint plugin_pdf) ----
    pdf_srv = MockIppServer(
        resolutions=(300,),
        formats=(b"application/pdf",),
        media_supported=(b"iso_a4_210x297mm",),
    )
    pdf_srv.start()
    try:
        os.environ["KP_IPP_PORT"] = str(pdf_srv.port)
        prof_buf = ctypes.create_string_buffer(8192)
        assert lib.kp_probe_ipp(b"127.0.0.1", 3000, prof_buf) == 0
        p1 = make_test_rgba(248, 350)
        p2 = make_test_rgba(248, 350)
        arr = (ctypes.c_void_p * 2)(ctypes.addressof(p1), ctypes.addressof(p2))
        err = ctypes.create_string_buffer(256)
        rc = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_IPP_631, KP_FMT_PDF,
            arr, 2, 248, 350, 300,
            1, 0, 1,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 12 PDF-only IPP rescue failed: {err.value.decode()}"
        assert len(pdf_srv.documents) == 1, f"Expected 1 PDF doc, got {len(pdf_srv.documents)}"
        raw_req = pdf_srv.documents[0]
        pdf_pos = raw_req.find(b"%PDF-")
        assert pdf_pos > 0, f"Expected %PDF- payload in IPP Send-Document"
        pdf_bytes = raw_req[pdf_pos:]
        assert b"/Count 2" in pdf_bytes, "Expected 2-page PDF"
        print("Test 12 (W5 PDF-only IPP rescue 2-page RGBA->PDF): OK")
    finally:
        pdf_srv.stop()

    # ---- Test 13 (W6): MuPDF Raw 9100 encoders (Color PCL5c, PostScript, Raw PDF) ----
    raw = MockRawServer()
    try:
        os.environ["KP_RAW_PORT"] = str(raw.port)
        p1 = make_test_rgba(248, 350)
        p2 = make_test_rgba(248, 350)
        arr = (ctypes.c_void_p * 2)(ctypes.addressof(p1), ctypes.addressof(p2))
        err = ctypes.create_string_buffer(256)

        # 13a: Color PCL5c
        rc = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_RAW_9100, KP_FMT_PCL5,
            arr, 2, 248, 350, 300,
            1, 0, 1,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 13a Color PCL5c failed: {err.value.decode()}"
        time.sleep(0.1)
        pclc = raw.received[-1]
        assert b"@PJL ENTER LANGUAGE=PCL" in pclc
        assert b"\x1b&l26A" in pclc, "Expected A4 paper code in Color PCL5c"
        pclc_ff = pclc.count(b"\x0c")
        assert pclc_ff == 2, f"Expected 2 pages in Color PCL5c, got {pclc_ff}"

        # 13b: PostScript (KP_FMT_PS = 1 << 7)
        KP_FMT_PS = 1 << 7
        rc = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_RAW_9100, KP_FMT_PS,
            arr, 2, 248, 350, 300,
            1, 0, 1,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 13b PostScript failed: {err.value.decode()}"
        time.sleep(0.1)
        ps = raw.received[-1]
        assert b"@PJL ENTER LANGUAGE=POSTSCRIPT" in ps
        assert b"%!PS-Adobe" in ps, f"Missing PS header: {ps[:80]!r}"
        assert b"%%Pages: 2" in ps or ps.count(b"showpage") >= 2

        # 13c: Raw PDF (KP_FMT_PDF)
        rc = lib.kp_print_pages_ex(
            b"127.0.0.1", KP_PORT_RAW_9100, KP_FMT_PDF,
            arr, 2, 248, 350, 300,
            1, 0, 1,
            b"iso_a4_210x297mm", 0, 0,
            err, len(err),
        )
        assert rc == 0, f"Test 13c Raw PDF failed: {err.value.decode()}"
        time.sleep(0.1)
        rpdf = raw.received[-1]
        assert b"@PJL ENTER LANGUAGE=PDF" in rpdf
        assert b"%PDF-" in rpdf and b"/Count 2" in rpdf
        print("Test 13 (W6 MuPDF Raw 9100 Color PCL5c + PS + PDF): OK")
    finally:
        raw.stop()

    print("ALL PRINT SIZING REGRESSION TESTS PASSED!")



if __name__ == "__main__":
    main()
