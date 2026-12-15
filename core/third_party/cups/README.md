# Embedded CUPS (libcups)

Source: CUPS 2.4.21 `cups/` library, bundled in `cups/` with its `LICENSE` and
`NOTICE`. Licensed under Apache-2.0, compatible with this project's GPL-3.0.

Build notes:

- Built as `libcups` (full library objects, not `libcupslite`), compiled
  directly into `libmikuprint` for Linux and Android; no system `libcups`
  dependency.
- `config.h` is based on the generated CUPS 2.4.21 configuration with optional
  host features trimmed (`HAVE_TLS`, `HAVE_ICONV_H`, `HAVE_LIBZ`,
  `HAVE_ARC4RANDOM`, `HAVE_EPOLL`, legacy `HAVE_STRLCPY`/`HAVE_STRLCAT`, etc.
  undefined), so the same source builds on glibc and Android bionic.
- `cups/thread.c`: `pthread_cancel()` is guarded under `__ANDROID__` because
  bionic API 24 does not declare it.
