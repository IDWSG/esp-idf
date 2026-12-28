idf_component_register(
    SRCS "app_main.c"
         "src/app_uart.c"
         "src/app_mqtt.c"
         "src/app_wifi.c"
         "src/ble_gap.c"
         "src/ble_gatt.c"
         "src/ble_prov.c"
    PRIV_REQUIRES mcp_over_mqtt mqtt esp_wifi esp_event esp_netif nvs_flash
                  bt esp_driver_uart esp_driver_gpio esp_system esp_hw_support
    INCLUDE_DIRS "." "inc"
)
