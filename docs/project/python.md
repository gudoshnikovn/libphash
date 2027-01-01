---
title: 'python-libphash: libphash for Python'
description: 'The official Python binding of libphash: how to install it, which libphash a version contains, and where its documentation and issues are.'
---

# Python binding

[python-libphash](https://gudoshnikovn.github.io/python-libphash/) is the official Python
binding, a separate project by the same maintainer. Its wheels contain libphash with the
bundled decoders, so there is nothing to compile, and its one dependency is cffi:

```sh
pip install python-libphash
```

```python
import libphash as ph

a = ph.hash("photo.jpg")            # pHash, a 64-bit int
b = ph.hash("photo_copy.jpg")
print(ph.hamming_distance(a, b))    # bits that differ
```

The package is called `python-libphash` and the module `libphash`. It needs CPython 3.10 or
later. There are wheels for Linux (x86-64 and arm64), macOS (arm64) and Windows (x86-64);
elsewhere pip builds it from source with a C compiler.

**Which libphash it contains.** From 2.0.1 on, a version is `X.Y.Z.N`: libphash `X.Y.Z`, and
revision `N` of the binding. Hashes from Python and from C are the same bits for the same
libphash version and settings. To keep a stored collection comparable, pin the library and
let the binding's fixes in: `pip install "python-libphash==X.Y.Z.*"`.

| | |
|---|---|
| Documentation | <https://gudoshnikovn.github.io/python-libphash/> |
| Package | <https://pypi.org/project/python-libphash/> |
| Source and issues | <https://github.com/gudoshnikovn/python-libphash> |

The algorithms, thresholds and measurements on this site hold for Python as well. To bind
libphash to another language, see [Writing a binding](../guide/bindings.md).
