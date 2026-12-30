idf_component_register(
    SRCS aquarium.cpp aquascape.cpp betta_scene.cpp bubbles.cpp clione.cpp critters.cpp fastmath.cpp fish_art.cpp
         gfx.cpp plants.cpp renderer.cpp rig.cpp scenery.cpp sim.cpp visitors.cpp
         aquarium_network.cpp network_screen.cpp clock_faces.cpp weather_forecast.cpp vibration.cpp
    INCLUDE_DIRS .
    PRIV_REQUIRES LovyanGFX esp_driver_gpio esp_driver_uart esp_timer nvs_flash
                  esp_wifi esp_event esp_netif esp_http_client mbedtls json bt
    EMBED_FILES assets/rock_garden.rgb565 assets/prism_driftwood.rgb565 assets/betta_loop.bfr)
