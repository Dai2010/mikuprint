#!/usr/bin/env python3
"""阶段 2 离线验证：固定 PDF 样本的页数、尺寸、像素哈希与错误路径。"""
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
KPCLI = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "kpcli")

EXPECT_HASH = {
    "p0_72": "94ae524ba4531321",
    "p1_72": "9dbcb6ed5e274c23",
    "fit": "82379ee41df0b1f7",
    "p0_300": "6a2f4696ead46be2",
}


def build_objects(objs, trailer_extra=""):
    out = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
    offsets = []
    for i, body in enumerate(objs, 1):
        offsets.append(len(out))
        out += f"{i} 0 obj\n".encode() + body + b"\nendobj\n"
    xref = len(out)
    out += f"xref\n0 {len(objs) + 1}\n0000000000 65535 f \n".encode()
    for off in offsets:
        out += f"{off:010d} 00000 n \n".encode()
    out += (f"trailer\n<< /Size {len(objs) + 1} /Root 1 0 R "
            f"{trailer_extra}>>\nstartxref\n{xref}\n%%EOF\n").encode()
    return bytes(out)


def stream(data, extra=""):
    return (f"<< /Length {len(data)} {extra}>>\nstream\n".encode() +
            data + b"\nendstream")


def make_fixtures(outdir):
    page1 = stream(
        b"0 0 0 rg 0 0 100 100 re f 1 0 0 rg 100 0 100 100 re f "
        b"1 1 1 rg BT /F1 16 Tf 110 10 Td (mikuprint) Tj ET")
    page2 = stream(b"0 1 0 rg 0 0 100 200 re f")
    valid = build_objects([
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R 5 0 R] /Count 2 >>",
        (b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 100] "
         b"/Resources << /Font << /F1 4 0 R >> >> /Contents 6 0 R >>"),
        b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
        (b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 200] "
         b"/Rotate 90 /Resources << >> /Contents 7 0 R >>"),
        page1,
        page2,
    ])
    with open(os.path.join(outdir, "valid.pdf"), "wb") as f:
        f.write(valid)

    pad_bytes = bytes.fromhex(
        "28bf4e5e4e758a4164004e56fffa01082e2e00b6d0683e802f0ca9fe6453697a")

    def pad(pw):
        return (pw + pad_bytes)[:32]

    def rc4(key, data):
        s = list(range(256))
        j = 0
        for i in range(256):
            j = (j + s[i] + key[i % len(key)]) & 255
            s[i], s[j] = s[j], s[i]
        out = bytearray()
        i = j = 0
        for b in data:
            i = (i + 1) & 255
            j = (j + s[i]) & 255
            s[i], s[j] = s[j], s[i]
            out.append(b ^ s[(s[i] + s[j]) & 255])
        return bytes(out)

    user_pw = b"miku"
    owner_pw = b"owner"
    o_val = rc4(hashlib.md5(pad(owner_pw)).digest()[:5], pad(user_pw))
    p_val = -4
    id0 = bytes.fromhex("0123456789abcdef0123456789abcdef")
    key = hashlib.md5(pad(user_pw) + o_val +
                      struct.pack("<i", p_val) + id0).digest()[:5]
    u_val = rc4(key, pad_bytes)
    enc_obj = (b"<< /Filter /Standard /V 1 /R 2 /O <" + o_val.hex().encode() +
               b"> /U <" + u_val.hex().encode() + b"> /P -4 >>")
    encrypted = build_objects([
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Contents 4 0 R >>",
        stream(b"0 0 0 rg 0 0 100 100 re f"),
        enc_obj,
    ], f"/Encrypt 5 0 R /ID [<{id0.hex()}> <{id0.hex()}>] ")
    with open(os.path.join(outdir, "encrypted.pdf"), "wb") as f:
        f.write(encrypted)

    with open(os.path.join(outdir, "corrupt.pdf"), "wb") as f:
        f.write(b"%PDF-1.4\n" + b"not a real pdf body " * 20)
    with open(os.path.join(outdir, "notpdf.pdf"), "wb") as f:
        f.write(b"hello world\n")
    return outdir


def run(*args):
    p = subprocess.run([KPCLI] + list(args), capture_output=True, text=True)
    return p.returncode, p.stdout, p.stderr


def parse_render(stdout):
    parts = stdout.strip().split()
    dims, bytes_, h = parts[0], parts[1], parts[2]
    w, hh = [int(x) for x in dims.split("x")]
    assert bytes_ == f"bytes={w * hh * 3}", stdout
    assert h.startswith("fnv64="), stdout
    return w, hh, h.split("=", 1)[1]


def check(cond, msg):
    if not cond:
        raise AssertionError(msg)


def main():
    tmp = tempfile.mkdtemp(prefix="kp-pdf-")
    try:
        make_fixtures(tmp)
        valid = os.path.join(tmp, "valid.pdf")
        enc = os.path.join(tmp, "encrypted.pdf")
        corrupt = os.path.join(tmp, "corrupt.pdf")
        notpdf = os.path.join(tmp, "notpdf.pdf")

        rc, out, err = run("pdfinfo", valid)
        check(rc == 0, f"pdfinfo valid rc={rc} {err}")
        check("pages=2" in out, out)
        check("page 0 200.00x100.00pt" in out, out)
        check("page 1 200.00x100.00pt" in out, out)

        rc, out, err = run("pdfinfo", valid, "mem")
        check(rc == 0 and "pages=2" in out, f"pdfinfo mem: rc={rc} {err}")

        # 页 0：72 dpi 200x100，左黑右红，右半有白色文字像素
        p0 = os.path.join(tmp, "p0.rgb")
        rc, out, err = run("pdfrender", valid, "0", "72", p0)
        check(rc == 0, f"render p0: {rc} {err}")
        w, h, digest = parse_render(out)
        check((w, h) == (200, 100), out)
        data = open(p0, "rb").read()
        check(len(data) == 200 * 100 * 3, "p0 bytes")
        px = lambda x, y: data[(y * 200 + x) * 3:(y * 200 + x) * 3 + 3]
        check(tuple(px(50, 50)) == (0, 0, 0), f"left pixel {px(50, 50)!r}")
        check(tuple(px(150, 50)) == (255, 0, 0), f"right pixel {px(150, 50)!r}")
        has_white = any(data[(y * 200 + x) * 3:(y * 200 + x) * 3 + 3] == b"\xff\xff\xff"
                        for y in range(75, 95) for x in range(105, 190))
        check(has_white, "text glyph pixels missing")
        check(digest == EXPECT_HASH["p0_72"], f"p0 hash {digest}")

        # 页 1：/Rotate 90 后显示尺寸仍是 200x100，整页绿色
        p1 = os.path.join(tmp, "p1.rgb")
        rc, out, err = run("pdfrender", valid, "1", "72", p1)
        check(rc == 0, f"render p1: {rc} {err}")
        w, h, digest = parse_render(out)
        check((w, h) == (200, 100), out)
        data = open(p1, "rb").read()
        check(data[:3] == b"\x00\xff\x00" and data[-3:] == b"\x00\xff\x00",
              "rotated page not green")
        check(digest == EXPECT_HASH["p1_72"], f"p1 hash {digest}")

        # fit 目标框
        rc, out, err = run("pdfrender", valid, "0", "fit", "100", "100")
        check(rc == 0, f"render fit: {rc} {err}")
        w, h, digest = parse_render(out)
        check((w, h) == (100, 50), out)
        check(digest == EXPECT_HASH["fit"], f"fit hash {digest}")

        # 300 dpi
        rc, out, err = run("pdfrender", valid, "0", "300")
        check(rc == 0, f"render 300: {rc} {err}")
        w, h, digest = parse_render(out)
        check((w, h) == (834, 417), out)
        check(digest == EXPECT_HASH["p0_300"], f"p0 300 hash {digest}")

        # 错误路径
        rc, out, err = run("pdfrender", valid, "5", "72")
        check(rc != 0 and "rc=-5" in err, f"bad page: {rc} {out} {err}")

        rc, out, err = run("pdfrender", valid, "0", "fit", "30000", "30000")
        check(rc != 0 and "rc=-6" in err and "尺寸过大" in err,
              f"huge fit: {rc} {err}")

        rc, out, err = run("pdfrender", valid, "0", "0")
        check(rc != 0 and "rc=-1" in err, f"dpi 0: {rc} {err}")

        rc, out, err = run("pdfinfo", enc)
        check(rc != 0 and "加密" in err, f"encrypted: {rc} {out} {err}")

        rc, out, err = run("pdfinfo", corrupt)
        check(rc != 0 and "无法解析" in err, f"corrupt: {rc} {out} {err}")

        rc, out, err = run("pdfinfo", notpdf)
        check(rc != 0 and "无法解析" in err, f"notpdf: {rc} {out} {err}")

        rc, out, err = run("pdfinfo", os.path.join(tmp, "missing.pdf"))
        check(rc != 0 and "打不开" in err, f"missing: {rc} {out} {err}")

        print("PDF 离线验证通过")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
