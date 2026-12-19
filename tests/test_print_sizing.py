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
                 media_supported=(b"iso_a4_210x297mm",), duplex=True):
        self.resolutions = resolutions
        self.formats = formats
        self.media_supported = media_supported
        self.duplex = duplex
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
        assert b"\x1b&l0L" in stream and b"\x1b&a0L" in stream, "Missing margin/perf-skip reset"
        assert b"\x1b*p0x0Y" in stream, "Missing cursor origin reset"
        assert b"\x1b&l1S" in stream, "Missing PCL5 duplex command"
        ff_count = stream.count(b"\x0c")
        assert ff_count == 2, f"Expected 2 form feeds, got {ff_count}"
        assert stream.count(b"\x1bE") == 2, "Expected ESC E only at job start and job end"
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
        assert doc[idx + 12 + 2] == 1, "Missing URF duplex page flag"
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
        assert stream[idx + 12 + 2] == 1, "Missing raw URF duplex page flag"
        print("Test 7 (multi-page URF raw single header + duplex): OK")
    finally:
        raw.stop()

    print("ALL PRINT SIZING REGRESSION TESTS PASSED!")


if __name__ == "__main__":
    main()
