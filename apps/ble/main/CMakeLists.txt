idf_component_register(
    SRCS "app_main.c" "src/ble_gap.c" "src/ble_gatt.c" "src/ble_ota.c" "src/ble_prov.c" "src/app_wifi.c"
    INCLUDE_DIRS "." "inc"
)
