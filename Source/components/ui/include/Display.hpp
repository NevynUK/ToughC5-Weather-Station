//
//  The ToughC5 display: ILI9342C panel on SPI (esp_lcd_ili9341), CHSC6540 touch and LVGL v9
//  through esp_lvgl_port.  See Documentation/Plan.md §5.3.
//
//  LVGL runs in esp_lvgl_port's own task.  Any other task must hold Lock() while it calls
//  LVGL or the methods below other than Start().
//
#pragma once

#include "Board.hpp"
#include "Touch.hpp"
#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "lvgl.h"

#include <atomic>
#include <cstdint>

namespace Ui
{

    class Display
    {
    public:
        //
        //  Power the panel and touch up, start the panel driver, LVGL and the touch input.
        //  The backlight stays off until Wake().
        //
        esp_err_t Start(Board::ToughC5 &board);

        //
        //  Backlight off and panel asleep; LVGL keeps running, and a touch only sets
        //  WakeRequested() (the touch is not passed to the widgets).
        //
        void Sleep();

        //
        //  Panel awake and backlight on at the current brightness.
        //
        void Wake();

        [[nodiscard]] bool IsAwake() const
        {
            return _awake;
        }

        //
        //  True once a touch has been seen while asleep; cleared by Wake().
        //
        [[nodiscard]] bool WakeRequested() const
        {
            return _wakeRequested;
        }

        //
        //  Backlight brightness in percent, applied now if awake and kept for Wake().
        //
        void SetBrightness(uint8_t percent);

        //
        //  Milliseconds since the last touch, or since NoteActivity().
        //
        [[nodiscard]] uint32_t InactiveMs() const;
        void NoteActivity();

        static bool Lock();
        static void Unlock();

    private:
        static void ReadTouch(lv_indev_t *indev, lv_indev_data_t *data);

        Board::ToughC5 *_board = nullptr;
        Board::Touch _touch;
        esp_lcd_panel_io_handle_t _panelIo = nullptr;
        esp_lcd_panel_handle_t _panel = nullptr;
        lv_display_t *_display = nullptr;
        lv_indev_t *_indev = nullptr;
        uint8_t _brightness = 80;
        std::atomic<bool> _awake {false};
        std::atomic<bool> _wakeRequested {false};

        //
        //  A touch that woke the display is held back from LVGL until the finger lifts, so
        //  that it does not also press whatever is under it.
        //
        bool _ignoreUntilRelease = false;
    };

} // namespace Ui
