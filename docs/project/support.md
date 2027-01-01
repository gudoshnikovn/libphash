---
title: 'libphash support: where to ask and what to attach'
description: 'Where to ask a question about libphash, report a bug or request a feature, and which details of the build and the image to attach.'
---

# Support

libphash has one maintainer and no paid support. Questions, bugs and ideas all go to
[GitHub issues](https://github.com/gudoshnikovn/libphash/issues), where the answer also
helps the next person. Search there first.

| You have | Go to |
|---|---|
| a question | the guide and the [API reference](../api/index.md); if they do not answer it, a [new issue](https://github.com/gudoshnikovn/libphash/issues/new/choose) from the *Question* form |
| a crash or memory error on a crafted file, or any other vulnerability | the private channel in the [security policy](security.md#reporting-a-vulnerability), never a public issue |
| any other crash, a wrong result or a build that fails | a new issue from the *Bug report* form |
| an idea or a missing feature | a new issue from the *Feature request* form |
| a problem with the Python package | the [issues of python-libphash](https://github.com/gudoshnikovn/python-libphash/issues) |

Three answers that are already written: hashes that stopped matching after an upgrade are
covered by the [migration guide](../guide/migration.md), an error code by
[Handling errors](../guide/errors.md), and a threshold by
[Comparing hashes](../theory/comparing.md).

## What to attach to a bug report

- **The build description**, one line that says which version and which decoders ran. Within
  one version of the library, the decoder is the only part of a build that changes a hash.

    ```c
    puts(ph_get_build_features()->description);
    ```

    Before 2.1, print `ph_get_build_info()`.

- **The system**: the operating system, the architecture and the compiler with its version.
- **How you got the library**: a prebuilt archive, CMake with which options, or the
  Makefile.
- **The shortest code that shows the problem**, with the error code and the text of
  [`ph_get_last_error_message()`](../api/errors.md#ph_get_last_error_message).
- **The image**, if the problem is in decoding or in a hash and you may share it. Attach
  it in a ZIP file, so that it arrives byte for byte.
