# Third-Party Software Notices

This document contains licensing information for third-party libraries bundled with **libphash** in the `vendor/` directory.

While **libphash** itself is licensed under the **MIT License**, the following components are subject to their respective licenses.

---

## 1. libjpeg-turbo

* **Project:** [https://libjpeg-turbo.org/](https://libjpeg-turbo.org/)
* **License:** IJG License (with the zlib License for the SIMD code)
* **Version:** 3.2.2, unmodified (git submodule, commit `1c00544ba99ec151c3f4aa3c93c099f9079950cc`)

libphash links libjpeg-turbo's **libjpeg API library** (`jpeg-static`, installed as
`phash_jpeg`). That library is covered by the IJG (Independent JPEG Group) License, whose
text is in `vendor/libjpeg-turbo/README.ijg`; its SIMD code is covered by the zlib
License, which the IJG License subsumes in this context. libjpeg-turbo's Modified
(3-clause) BSD License covers its TurboJPEG API library and build system, which libphash's
binaries do not contain; `vendor/libjpeg-turbo/LICENSE.md` has the full terms.

The IJG License requires this statement in the documentation of any binary that
contains the library:

*This software is based in part on the work of the Independent JPEG Group.*

---

## 2. libpng

* **Project:** [http://www.libpng.org/pub/png/libpng.html](http://www.libpng.org/pub/png/libpng.html)
* **License:** libpng License 2.0
* **Version:** 1.6.59, unmodified (git submodule, commit `cd952f49f95bb27154ae77dbb103032d95f6e580`)

PNG Reference Library License version 2 (`vendor/libpng/LICENSE`, which also carries
the version 1 terms for older libpng releases):

Copyright (c) 1995-2026 The PNG Reference Library Authors.
Copyright (c) 2018-2026 Cosmin Truta.
Copyright (c) 2000-2002, 2004, 2006-2018 Glenn Randers-Pehrson.
Copyright (c) 1996-1997 Andreas Dilger.
Copyright (c) 1995-1996 Guy Eric Schalnat, Group 42, Inc.

The software is supplied "as is", without warranty of any kind, express or implied,
including, without limitation, the warranties of merchantability, fitness for a
particular purpose, title, and non-infringement. In no event shall the Copyright owners,
or anyone distributing the software, be liable for any damages or other liability,
whether in contract, tort or otherwise, arising from, out of, or in connection with the
software, or the use or other dealings in the software, even if advised of the
possibility of such damage.

Permission is hereby granted to use, copy, modify, and distribute this software, or
portions hereof, for any purpose, without fee, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not claim that you
   wrote the original software. If you use this software in a product, an acknowledgment
   in the product documentation would be appreciated, but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This Copyright notice may not be removed or altered from any source or altered source
   distribution.

---

## 3. stb_image.h

* **Project:** [https://github.com/nothings/stb](https://github.com/nothings/stb)
* **License:** Public Domain / MIT / Unlicense
* **Vendored version:** v2.34, **locally modified** (`vendor/stb_image.h`, SHA-256 `eab2a00749d283716a16fa64700bf8c4018320c10b72b7f242eeb1670ee42678`; upstream path `nothings/stb/master/stb_image.h`; upstream commit `21866938dc8288aec83f31bb02e655a0d3847cd7`; upstream SHA-256 `dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020`; local patch: `vendor/patches/stb_image.h.patch`)

This software is dual-licensed to the public domain and under the following license: you are free to use this software under the terms of the MIT license or the Unlicense.

Copyright (c) 2017 Sean Barrett.

**Modifications by the libphash authors:** allocation failures inside the zlib entry points and inside the allocating format probes are made visible through `stbi_failure_reason()` instead of being lost or overwritten, truncated flat HDR pixels fail decoding, and both BMP height bounds use signed comparisons for top-down images. Each change is marked in the file with `/* libphash local patch (not upstream): ... */`, the whole change is `vendor/patches/stb_image.h.patch`, and the reasoning is in `docs/development.md`. Both licenses permit modification; the notice above is retained, and this paragraph records the change as required of a modified copy.

---

## 4. libwebp

* **Project:** [https://developers.google.com/speed/webp/](https://developers.google.com/speed/webp/)
* **License:** BSD 3-Clause License
* **Version:** 1.6.0, unmodified (git submodule, commit `4fa21912338357f89e4fd51cf2368325b59e9bd9`)

Copyright (c) 2010, Google Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided with the distribution.
3. Neither the name of Google nor the names of its contributors may be used to endorse or promote products derived from this software without specific prior written permission.

---

## 5. stb_image_resize2.h

* **Project:** [nothings/stb_image_resize](https://github.com/nothings/stb_image_resize)
* **License:** MIT / Unlicense
* **Vendored version:** v2.51, **locally modified** (`vendor/stb_image_resize2.h`, SHA-256 `fa232e38d4c4c05e915e8ca2e493943129dc6dabcc988ede3b82ffd8e47adc94`; upstream path `nothings/stb_image_resize/main/stb_image_resize2.h`; upstream commit `a4f303e34a92d1410d510cbe85a1781ce4b8c9fd`; upstream SHA-256 `9a653683b5fafba0f5c7911d163ede7d92c64dcd1e482407bd8b44aa155925ce`; local patch: `vendor/patches/stb_image_resize2.h.patch`)

**Modifications by the libphash authors:** a static variable that only upstream's tests read is removed, so that concurrent resizes do not write to shared memory, and two four-byte writes of the SIMD output go through `memcpy()`, since a row of bytes may start at any address. Each change is marked in the file with `/* libphash local patch (not upstream): ... */`, and the whole change is `vendor/patches/stb_image_resize2.h.patch`.

```text
This software is available under 2 licenses -- choose whichever you prefer.
------------------------------------------------------------------------------
ALTERNATIVE A - MIT License
Copyright (c) 2017 Sean Barrett
Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
------------------------------------------------------------------------------
ALTERNATIVE B - Public Domain (www.unlicense.org)
This is free and unencumbered software released into the public domain.
Anyone is free to copy, modify, publish, use, compile, sell, or distribute this
software, either in source code form or as a compiled binary, for any purpose,
commercial or non-commercial, and by any means.
In jurisdictions that recognize copyright laws, the author or authors of this
software dedicate any and all copyright interest in the software to the public
domain. We make this dedication for the benefit of the public at large and to
the detriment of our heirs and successors. We intend this dedication to be an
overt act of relinquishment in perpetuity of all present and future rights to
this software under copyright law.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```

---

## 6. zlib-ng

* **Project:** [https://github.com/zlib-ng/zlib-ng](https://github.com/zlib-ng/zlib-ng)
* **License:** zlib License
* **Version:** 2.3.3, unmodified (git submodule, commit `12731092979c6d07f42da27da673a9f6c7b13586`)

(C) 1995-2024 Jean-loup Gailly and Mark Adler

This software is provided 'as-is', without any express or implied warranty. In no event will the authors be held liable for any damages arising from the use of this software.

Permission is granted to anyone to use this software for any purpose, including commercial applications, and to alter it and redistribute it freely, subject to the restrictions listed in the zlib license.

---

## 7. FDLIBM

* **Project:** FDLIBM 5.3 (Sun Microsystems), as carried by FreeBSD msun ([https://github.com/freebsd/freebsd-src/tree/main/lib/msun](https://github.com/freebsd/freebsd-src/tree/main/lib/msun))
* **License:** the FDLIBM notice below

`src/detmath.c` holds the algorithms and constants of FDLIBM's `k_cos.c`, `k_sin.c`,
`e_exp.c`, `e_log.c` and `s_cbrt.c` (FreeBSD revisions 1.12, 1.11, 1.14, 1.15 and 1.17),
rewritten for double precision only, and keeps their notices:

Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
Developed at SunSoft, a Sun Microsystems, Inc. business.
Permission to use, copy, modify, and distribute this software is freely granted,
provided that this notice is preserved. (`k_cos.c`, `k_sin.c`, `e_log.c`)

Copyright (C) 2004 by Sun Microsystems, Inc. All rights reserved.
Permission to use, copy, modify, and distribute this software is freely granted,
provided that this notice is preserved. (`e_exp.c`)

Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
Developed at SunPro, a Sun Microsystems, Inc. business.
Permission to use, copy, modify, and distribute this software is freely granted,
provided that this notice is preserved. Optimized by Bruce D. Evans. (`s_cbrt.c`)

---

### Summary Table

| Library | Directory | License Type |
| --- | --- | --- |
| **libjpeg-turbo** | `vendor/libjpeg-turbo` | IJG (zlib for SIMD) |
| **libpng** | `vendor/libpng` | libpng License 2.0 |
| **libwebp** | `vendor/libwebp` | BSD 3-Clause |
| **stb_image** | `vendor/stb_image.h` | Public Domain (MIT) |
| **stb_image_resize2** | `vendor/stb_image_resize2.h` | Public Domain (MIT) |
| **zlib-ng** | `vendor/zlib-ng` | zlib License |
| **FDLIBM** | `src/detmath.c` | FDLIBM notice |

The four libraries in directories of their own are git submodules, each at an upstream
release tag; `git submodule status` prints the commits named above. The two stb headers are
copied into `vendor/`, each with a local patch described in its section and in
`docs/development.md`.
`scripts/vendor/check_stb_patches.sh` verifies each pinned download and compares the
result after any recorded patch with the vendored file byte for byte.
