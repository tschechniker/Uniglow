# scripts/embed_hook.py writes the web interface into the "generated" folder.
idf_component_register(
    SRCS "platform/esp32/access_point.cpp"
         "platform/esp32/dmx_output.cpp"
         "platform/esp32/main.cpp"
         "platform/esp32/nvs_storage.cpp"
         "platform/esp32/ota_target.cpp"
         "platform/esp32/selftest/dmx_selftest.cpp"
         "platform/sockets/dns_responder.cpp"
         "platform/sockets/web_files.cpp"
         "platform/sockets/web_server.cpp"
    INCLUDE_DIRS "." "${CMAKE_BINARY_DIR}/generated"
    PRIV_REQUIRES app_update esp_driver_gpio esp_driver_gptimer esp_driver_mcpwm esp_driver_uart
                  esp_event esp_hal_mcpwm esp_netif esp_partition esp_rom esp_timer esp_wifi lwip
                  nvs_flash
)
