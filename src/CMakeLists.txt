idf_component_register(
    SRCS "demo_show.cpp" "platform/esp32/main.cpp"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_timer
)
