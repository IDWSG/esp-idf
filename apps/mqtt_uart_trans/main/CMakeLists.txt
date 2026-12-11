idf_component_register(
    SRCS "app_main.c" "app_mqtt.c" "app_uart.c" "ble_prov.c"
    PRIV_REQUIRES esp_wifi esp_event nvs_flash esp-mqtt protocol_examples_common bt
    INCLUDE_DIRS "."
    # EMBED_TXTFILES "mosquitto.org.crt"
    REQUIRES esp_driver_uart esp_driver_gpio
)
