# Qziplib vendor adaptations

Vendor files retain their licenses and upstream copyrights. Qziplib pins the
copies inherited from the dev commit in SOURCE_REVISION; no build downloads
new versions.

The default bundled build prefixes public zlib-ng symbols using its
ZLIB_SYMBOL_PREFIX option. cmake/zlib_private_prefix.h supplies the private
symbols absent from the upstream prefix list for this pinned version. Three
small additions in zlibng/deflate.c, inflate.c and infback.c reapply a private
prefix after upstream code undefines its public init macro. These changes
only rename symbols; compression behavior and bitstreams are unchanged.

bzip2, libdeflate and libsais are prefixed through a CMake-generated private
header passed consistently to their compilation and Qziplib compilation.
When updating any dependency, rebuild, inspect nm exports of both the shared
library and vendor archives, and rerun the install/consumer coexistence tests.
