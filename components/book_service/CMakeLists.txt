idf_component_register(
    SRCS
        "book_service.cpp"
        "book_text_builder.cpp"
        "epub_reader.cpp"
        "html_text.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_rom heap log storage_service
)

target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
