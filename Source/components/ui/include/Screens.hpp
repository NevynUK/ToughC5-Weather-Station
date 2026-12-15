//
//  The LVGL screens: splash, current readings and settings (Documentation/Plan.md §5.3).
//
//  All methods call LVGL, so the caller must hold Display::Lock().
//
#pragma once

#include "Readings.hpp"
#include "lvgl.h"

#include <cstdint>

namespace Ui
{

    //
    //  Settings edited on the settings screen.  Held in RAM for now; they move to NVS with the
    //  store/ component.
    //
    struct Settings
    {
        uint8_t brightnessPercent = 80;
        uint16_t sampleIntervalIndex = 1;   //  Into SAMPLE_INTERVALS in Screens.cpp.
        uint16_t transmitIntervalIndex = 1; //  Into TRANSMIT_INTERVALS in Screens.cpp.
    };

    class Screens
    {
    public:
        //
        //  Called from the LVGL task while the brightness slider moves.
        //
        using BrightnessChanged = void (*)(uint8_t percent, void *context);

        void Create(const Settings &settings, BrightnessChanged brightnessChanged, void *context);

        void ShowSplash(uint32_t durationMs);
        void ShowReadings();

        //
        //  Show new readings (the readings screen keeps them while another screen is up).
        //
        void Update(const Readings &readings);

        [[nodiscard]] const Settings &CurrentSettings() const
        {
            return _settings;
        }

    private:
        //
        //  One tile of the readings screen: caption, value and a detail line.
        //
        struct Tile
        {
            lv_obj_t *value = nullptr;
            lv_obj_t *detail = nullptr;
        };

        void CreateSplash();
        void CreateReadings();
        void CreateSettings();
        static Tile CreateTile(lv_obj_t *parent, int32_t x, int32_t y, const char *caption);
        static lv_obj_t *CreateSettingsRow(lv_obj_t *parent, const char *name);
        static void LoadScreen(lv_obj_t *screen);

        static void OnSettingsClicked(lv_event_t *event);
        static void OnCloseClicked(lv_event_t *event);
        static void OnBrightnessChanged(lv_event_t *event);
        static void OnSampleIntervalChanged(lv_event_t *event);
        static void OnTransmitIntervalChanged(lv_event_t *event);

        Settings _settings;
        BrightnessChanged _brightnessChanged = nullptr;
        void *_context = nullptr;

        lv_obj_t *_splash = nullptr;
        lv_obj_t *_splashProgress = nullptr;
        lv_obj_t *_readings = nullptr;
        lv_obj_t *_settingsScreen = nullptr;
        lv_obj_t *_sampleDropdown = nullptr;
        lv_obj_t *_transmitDropdown = nullptr;

        Tile _temperature;
        Tile _humidity;
        Tile _pressure;
        Tile _wind;
        lv_obj_t *_windDirection = nullptr;
        Tile _rain;
        Tile _uv;
        lv_obj_t *_batteryIcon = nullptr;
        lv_obj_t *_battery = nullptr;
        lv_obj_t *_wifi = nullptr;
        lv_obj_t *_footer = nullptr;
    };

} // namespace Ui
