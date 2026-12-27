# scripts/embed_hook.py writes the web interface into the "generated" folder.
idf_component_register(
    SRCS "platform/esp32/access_point.cpp"
         "platform/esp32/main.cpp"
         "platform/esp32/nvs_storage.cpp"
         "platform/sockets/dns_responder.cpp"
         "platform/sockets/web_files.cpp"
         "platform/sockets/web_server.cpp"
    INCLUDE_DIRS "." "${CMAKE_BINARY_DIR}/generated"
    PRIV_REQUIRES esp_event esp_netif esp_partition esp_rom esp_timer esp_wifi lwip nvs_flash
)
