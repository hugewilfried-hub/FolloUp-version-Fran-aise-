idf_component_register(
    SRCS "journal_service.cpp"
    INCLUDE_DIRS "include"
    REQUIRES recording_service
    PRIV_REQUIRES esp_hw_support log mbedtls nvs_flash storage_service
)

target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
