if(LAB_ROLE STREQUAL "runner")
    idf_component_register(SRCS "lab.c" INCLUDE_DIRS "."
        EMBED_FILES "candidate.bin" "other_board.bin"
        PRIV_REQUIRES app_update esp_app_format esp_system)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE LAB_RUNNER=1)
else()
    idf_component_register(SRCS "lab.c" INCLUDE_DIRS "."
        PRIV_REQUIRES app_update esp_app_format esp_system)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE LAB_RUNNER=0)
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE LAB_PROJECT_NAME="vault_lab_${LAB_BOARD}")
