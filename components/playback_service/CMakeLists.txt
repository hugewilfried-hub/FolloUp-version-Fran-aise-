idf_component_register(
    SRCS "playback_service.cpp"
    INCLUDE_DIRS "include"
    REQUIRES board audio_hal recording_service
    PRIV_REQUIRES esp_audio_codec freertos
)

target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
