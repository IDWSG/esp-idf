idf_component_register(
    SRCS "app_main.c" "app_mqtt.c" "app_uart.c" "ble_prov.c"
    PRIV_REQUIRES esp_wifi esp_event nvs_flash mqtt bt esp-tls
    INCLUDE_DIRS "."
    # EMBED_TXTFILES "mosquitto.org.crt"
    REQUIRES esp_driver_uart esp_driver_gpio
)
