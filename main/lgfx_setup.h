#pragma once

#include <LovyanGFX.hpp>
#include "sdkconfig.h"

// Keep the SPI clock conservative for a separate panel connected by wires.
class LGFX : public lgfx::LGFX_Device {
    lgfx::Panel_ST7789 _panel;
    lgfx::Bus_SPI      _bus;

public:
    LGFX()
    {
        {
            auto cfg = _bus.config();
            cfg.spi_host    = SPI2_HOST;
            cfg.spi_mode    = 0;
            cfg.freq_write  = 40'000'000;
            cfg.freq_read   = 16000000;
            cfg.spi_3wire   = false;
            cfg.use_lock    = true;
            cfg.dma_channel = SPI_DMA_CH_AUTO;
            cfg.pin_sclk = CONFIG_AQUARIUM_TFT_SCLK;
            cfg.pin_mosi = CONFIG_AQUARIUM_TFT_MOSI;
            cfg.pin_miso = -1;
            cfg.pin_dc   = CONFIG_AQUARIUM_TFT_DC;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            auto cfg = _panel.config();
            cfg.pin_cs   = CONFIG_AQUARIUM_TFT_CS;
            cfg.pin_rst  = CONFIG_AQUARIUM_TFT_RST;
            cfg.pin_busy = -1;
            cfg.panel_width     = 240;   // 1.54" square panel; setRotation(0) -> 240x240
            cfg.panel_height    = 240;
            cfg.offset_x        = 0;
            cfg.offset_y        = CONFIG_AQUARIUM_TFT_OFFSET_Y;
            cfg.offset_rotation = 0;
            cfg.readable        = false;
            cfg.invert          = true;
            cfg.rgb_order       = false; // BGR
            cfg.dlen_16bit      = false;
            cfg.bus_shared      = false;
            _panel.config(cfg);
        }
        setPanel(&_panel);
    }
};
