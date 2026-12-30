idf_component_register(SRCS "app.c" "screen.c"
  INCLUDE_DIRS "." PRIV_REQUIRES esp_driver_uart esp_driver_gpio esp_driver_spi esp_lcd esp_wifi esp_http_client esp_event esp_netif nvs_flash esp_timer esp_system esp_hw_support
  EMBED_FILES "glyphs.bin")
