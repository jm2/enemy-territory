# Checkout-independent compiler output, from the Quake III port (its #578).
# CMake passes every source by its absolute path, and assert() and other
# __FILE__ users then put the checkout directory into the PEF: one commit built
# in two directories gave two pef_sha256 values. -ffile-prefix-map (GCC 8 and
# later) rewrites the source tree to "." in __FILE__. XCOFF's file symbols keep
# the whole path, so ET.xcoff, which never goes to the Mac, still differs. A
# build tree outside the source tree is rewritten to "build". GCC tries the last
# map first, so the source tree map comes last and wins when one tree lies
# inside the other.
if(NOT CMAKE_BINARY_DIR STREQUAL CMAKE_SOURCE_DIR)
    add_compile_options("-ffile-prefix-map=${CMAKE_BINARY_DIR}=build")
endif()
add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.")
