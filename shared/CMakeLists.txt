# Static library lo_reach: key derivation, sealing and the outer-network trace, with the third-party code.
# Used by linux/CMakeLists.txt and android/app/src/main/cpp/CMakeLists.txt.
set(LO_TP "${CMAKE_CURRENT_LIST_DIR}/third_party")

set(LO_UPSTREAM_SOURCES
  "${LO_TP}/monocypher/monocypher.c"
  "${LO_TP}/monocypher/optional/monocypher-ed25519.c"
  "${LO_TP}/kcp/ikcp.c"
  "${LO_TP}/secp256k1/src/secp256k1.c"
  "${LO_TP}/secp256k1/src/precomputed_ecmult.c"
  "${LO_TP}/secp256k1/src/precomputed_ecmult_gen.c"
)

add_library(lo_reach STATIC
  "${CMAKE_CURRENT_LIST_DIR}/reach/lo_seal.c"
  "${CMAKE_CURRENT_LIST_DIR}/reach/lo_trace.c"
  "${CMAKE_CURRENT_LIST_DIR}/reach/lo_find.c"
  ${LO_UPSTREAM_SOURCES}
)
set_target_properties(lo_reach PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(lo_reach
  PUBLIC "${CMAKE_CURRENT_LIST_DIR}/reach"
  PRIVATE "${LO_TP}/monocypher" "${LO_TP}/monocypher/optional" "${LO_TP}/kcp" "${LO_TP}/secp256k1/include"
)
# Small signing and verification tables; only the two modules that Nostr needs.
target_compile_definitions(lo_reach PRIVATE
  _GNU_SOURCE
  SECP256K1_STATIC
  ENABLE_MODULE_EXTRAKEYS=1
  ENABLE_MODULE_SCHNORRSIG=1
  ECMULT_WINDOW_SIZE=6
  COMB_BLOCKS=11
  COMB_TEETH=6
)
target_compile_options(lo_reach PRIVATE -ffunction-sections -fdata-sections -fvisibility=hidden)
# Our own files are held to the strict flags; upstream files are compiled as they come.
set_source_files_properties(
  "${CMAKE_CURRENT_LIST_DIR}/reach/lo_seal.c"
  "${CMAKE_CURRENT_LIST_DIR}/reach/lo_trace.c"
  "${CMAKE_CURRENT_LIST_DIR}/reach/lo_find.c"
  PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Werror"
)
set_source_files_properties(${LO_UPSTREAM_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")
