idf_component_register(SRCS main.c lcd.c touch.c img_focus.c
                    INCLUDE_DIRS "."
                    REQUIRES esp_driver_ledc
                    )
