idf_component_register(SRCS main.c lcd.c touch.c img_logo.c bt_spp.c telemetry.c ui_settings.c elm327.c ui_common.c ui_pages.c
                    INCLUDE_DIRS "."
                    REQUIRES esp_driver_ledc bt nvs_flash esp_timer
                    )
