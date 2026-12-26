cmake_minimum_required(VERSION 3.8)

project(bcdec)

# bcdec is a single-header, public-domain / MIT-licensed BCn texture
# decompression library. Compile its implementation as a small static library
# and expose this vendored folder as its public include directory.
add_library(bcdec STATIC
    bcdec.h
    bcdec_impl.c
)
target_include_directories(bcdec PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
