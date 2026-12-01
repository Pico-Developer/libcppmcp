# Third-Party Notices

`libCppMcp` depends on third-party open-source software. Those components remain
under their own licenses.

## jsoncons

- Version used by the fallback CMake download: 1.8.1
- Project: <https://github.com/danielaparker/jsoncons>
- License: Boost Software License 1.0
- Full bundled license text: `third_party/jsoncons/LICENSE`

When no build target supplies `jsoncons`, CMake downloads this pinned version.
It remains a private implementation dependency: generated `out/` packages do
not install its headers or CMake metadata and downstream CppMcp consumers do
not need to find it. The license text remains packaged because CppMcp's static
library implementation is compiled from these headers.

## POCO C++ Libraries

- Version built by the cross-platform dependency helper: 1.15.2
- Project: <https://pocoproject.org/>
- License: Boost Software License 1.0

POCO Net, NetSSL, Crypto, Util, and Foundation are mandatory dependencies.
Native builds discover a package-manager installation. Cross builds download
the pinned source archive after SHA-256 verification, build static libraries,
and place their headers, libraries, CMake files, and license notices in the
target package. The sources are cached under `build/dependencies` and are not
committed to this repository.

The pinned static POCO build embeds support code documented by POCO's own
`dependencies/README.md`, including zlib, PCRE2, utf8proc,
double-conversion, Tessil ordered-map, and—on Windows—wepoll. Generated
packages include the corresponding dependency table and license texts under
`share/licenses/CppMcp/third_party/poco`.

## OpenSSL

- Version built by the cross-platform dependency helper: 3.5.7
- Project: <https://www.openssl.org/>
- OpenSSL 3 license: Apache License 2.0

OpenSSL Crypto and SSL are mandatory dependencies. Native builds discover a
package-manager installation. Cross builds download the pinned source archive
after SHA-256 verification and build static libraries for the selected target.
Generated cross packages include OpenSSL headers, libraries, CMake metadata,
and the Apache 2.0 license under
`share/licenses/CppMcp/third_party/openssl`.
