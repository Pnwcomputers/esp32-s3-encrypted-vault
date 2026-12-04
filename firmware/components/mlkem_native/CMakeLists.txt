# ML-KEM-768 (FIPS 203) from the vendored mlkem-native release; see README.md.
idf_component_register(
    SRCS "vault_mlkem.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "." "mlkem"
    PRIV_REQUIRES esp_hw_support heap)

# Upstream code is kept byte-for-byte; silence only warnings it triggers under
# ESP-IDF's -Werror set, scoped to this component.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-function)
