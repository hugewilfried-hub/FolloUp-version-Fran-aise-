idf_component_register(
    SRCS
        "story_service.cpp"
        "story_zip.cpp"
        "story_picture.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_rom heap log json storage_service book_service freertos
)

target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
