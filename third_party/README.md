# Third party sources

Sources copied from upstream, unchanged unless noted below, each with its license file beside it. They are built by `CMakeLists.txt` in this folder as static libraries `plynth::xatlas` and `plynth::ufbx`, and include their headers as `xatlas.h` and `ufbx.h`.

- xatlas, MIT, https://github.com/jpcy/xatlas, commit f700c7790aaa030e794b52ba7791a05c085faf0c (files `source/xatlas/xatlas.cpp` and `xatlas.h`). Two changes of our own: the library no longer misses the call that ends its threads, and it finds the faces of a UV chart by UV and material together, which is much faster with thousands of charts and gives the same result
- ufbx, MIT or public domain, https://github.com/ufbx/ufbx, commit 29903ab594e6c569e41ec1bf683aff23a5356116 (files `ufbx.c` and `ufbx.h`)
