//
//  The LVGL screens.  See Screens.hpp.
//
//  The panel is 320 x 240.  The built-in Montserrat fonts cover ASCII, the degree sign and
//  LVGL's symbols only, so the text sticks to those.
//
#include "Screens.hpp"

#include "esp_app_desc.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>

//
//  Colours.
//
static constexpr uint32_t COLOUR_BACKGROUND = 0x0A1830;
static constexpr uint32_t COLOUR_TILE = 0x16294A;
static constexpr uint32_t COLOUR_TEXT = 0xF2F5F8;
static constexpr uint32_t COLOUR_MUTED = 0x8C9BAD;
static constexpr uint32_t COLOUR_ACCENT = 0x4FB3E8;
static constexpr uint32_t COLOUR_WARNING = 0xE8A33D;

//
//  Layout of the readings screen: a 32-pixel top bar, two rows of three 100 x 88 tiles,
//  and a footer line.
//
static constexpr int32_t SCREEN_WIDTH = 320;
static constexpr int32_t TOP_BAR_HEIGHT = 32;
static constexpr int32_t TILE_WIDTH = 100;
static constexpr int32_t TILE_HEIGHT = 88;
static constexpr int32_t TILE_GAP = 6;
static constexpr int32_t TILE_LEFT = 4;
static constexpr int32_t TILE_TOP = TOP_BAR_HEIGHT + 4;
static constexpr int32_t TILE_PADDING = 7;
static constexpr int32_t TILE_RADIUS = 8;
static constexpr int32_t TILE_VALUE_Y = 22;
static constexpr int32_t WIND_DIRECTION_OFFSET_Y = 8; //  Lines the 14 px text up with the 24 px value.
static constexpr int32_t FOOTER_Y = -3;
static constexpr int32_t BAR_PADDING = 8;
static constexpr int32_t ICON_BUTTON_WIDTH = 48;
static constexpr int32_t ICON_BUTTON_HEIGHT = 30;
static constexpr int32_t STATUS_GAP = 8;

//
//  Splash screen.
//
static constexpr int32_t SPLASH_TITLE_Y = -36;
static constexpr int32_t SPLASH_SUBTITLE_Y = 6;
static constexpr int32_t SPLASH_VERSION_Y = 28;
static constexpr int32_t SPLASH_BAR_WIDTH = 220;
static constexpr int32_t SPLASH_BAR_HEIGHT = 6;
static constexpr int32_t SPLASH_BAR_Y = -30;
static constexpr int32_t PROGRESS_MAX = 100;

//
//  Settings screen.
//
static constexpr int32_t CLOSE_BUTTON_WIDTH = 96;
static constexpr int32_t SETTINGS_ROW_GAP = 6;
static constexpr int32_t SETTINGS_PADDING = 8;
static constexpr int32_t SLIDER_WIDTH = 150;
static constexpr int32_t DROPDOWN_WIDTH = 110;
static constexpr int32_t BRIGHTNESS_MIN = 10;
static constexpr int32_t BRIGHTNESS_MAX = 100;

static constexpr uint32_t SCREEN_FADE_MS = 250;
static constexpr uint32_t SECONDS_PER_MINUTE = 60;
static constexpr uint32_t SECONDS_PER_HOUR = 3600;
static constexpr float LUX_PER_KILOLUX = 1000.0F;

static const char * const SAMPLE_INTERVALS = "30 s\n1 min\n5 min\n10 min";
static const char * const TRANSMIT_INTERVALS = "5 min\n15 min\n30 min\n1 hour";

//
//  Compass point for a wind direction in degrees: 16 points, 22.5 degrees apart.
//
static const char *CompassPoint(uint16_t degrees)
{
    static const char * const POINTS[] = {"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE", "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
    static constexpr uint32_t POINT_COUNT = sizeof(POINTS) / sizeof(POINTS[0]);
    static constexpr uint32_t FULL_CIRCLE_TENTHS = 3600;
    static constexpr uint32_t TENTHS_PER_DEGREE = 10;
    const uint32_t tenths = (static_cast<uint32_t>(degrees) * TENTHS_PER_DEGREE) % FULL_CIRCLE_TENTHS;
    const uint32_t step = FULL_CIRCLE_TENTHS / POINT_COUNT;
    return POINTS[((tenths + (step / 2)) / step) % POINT_COUNT];
}

static lv_obj_t *CreateLabel(lv_obj_t *parent, const lv_font_t *font, uint32_t colour, const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(colour), 0);
    lv_label_set_text(label, text);
    return label;
}

static lv_obj_t *CreateScreen()
{
    lv_obj_t *screen = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOUR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(screen, false);
    return screen;
}

static lv_obj_t *CreateButton(lv_obj_t *parent, int32_t width, const char *text)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, width, ICON_BUTTON_HEIGHT);
    lv_obj_set_style_bg_color(button, lv_color_hex(COLOUR_TILE), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(COLOUR_ACCENT), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_t *label = CreateLabel(button, &lv_font_montserrat_14, COLOUR_TEXT, text);
    lv_obj_center(label);
    return button;
}

static void SetTextFormatted(lv_obj_t *label, const char *format, ...) __attribute__((format(printf, 2, 3)));

static void SetTextFormatted(lv_obj_t *label, const char *format, ...)
{
    static constexpr size_t TEXT_SIZE = 48;
    char text[TEXT_SIZE];
    va_list arguments;
    va_start(arguments, format);
    (void) vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    lv_label_set_text(label, text);
}

static void SetProgress(void *bar, int32_t value)
{
    lv_bar_set_value(static_cast<lv_obj_t *>(bar), value, LV_ANIM_OFF);
}

void Ui::Screens::Create(const Settings &settings, BrightnessChanged brightnessChanged, void *context)
{
    _settings = settings;
    _brightnessChanged = brightnessChanged;
    _context = context;

    lv_display_t *display = lv_display_get_default();
    lv_theme_t *theme = lv_theme_default_init(display, lv_color_hex(COLOUR_ACCENT), lv_color_hex(COLOUR_WARNING), true, &lv_font_montserrat_14);
    lv_display_set_theme(display, theme);

    CreateSplash();
    CreateReadings();
    CreateSettings();
}

void Ui::Screens::CreateSplash()
{
    _splash = CreateScreen();

    lv_obj_t *title = CreateLabel(_splash, &lv_font_montserrat_32, COLOUR_TEXT, "Weather Station");
    lv_obj_align(title, LV_ALIGN_CENTER, 0, SPLASH_TITLE_Y);

    lv_obj_t *subtitle = CreateLabel(_splash, &lv_font_montserrat_14, COLOUR_MUTED, "M5Stack ToughC5  -  ESP32-C5");
    lv_obj_align(subtitle, LV_ALIGN_CENTER, 0, SPLASH_SUBTITLE_Y);

    const esp_app_desc_t *app = esp_app_get_description();
    lv_obj_t *version = CreateLabel(_splash, &lv_font_montserrat_14, COLOUR_MUTED, "");
    SetTextFormatted(version, "Firmware %s", app->version);
    lv_obj_align(version, LV_ALIGN_CENTER, 0, SPLASH_VERSION_Y);

    _splashProgress = lv_bar_create(_splash);
    lv_obj_set_size(_splashProgress, SPLASH_BAR_WIDTH, SPLASH_BAR_HEIGHT);
    lv_bar_set_range(_splashProgress, 0, PROGRESS_MAX);
    lv_obj_set_style_bg_color(_splashProgress, lv_color_hex(COLOUR_TILE), LV_PART_MAIN);
    lv_obj_set_style_bg_color(_splashProgress, lv_color_hex(COLOUR_ACCENT), LV_PART_INDICATOR);
    lv_obj_align(_splashProgress, LV_ALIGN_BOTTOM_MID, 0, SPLASH_BAR_Y);
}

Ui::Screens::Tile Ui::Screens::CreateTile(lv_obj_t *parent, int32_t x, int32_t y, const char *caption)
{
    lv_obj_t *tile = lv_obj_create(parent);
    lv_obj_set_pos(tile, x, y);
    lv_obj_set_size(tile, TILE_WIDTH, TILE_HEIGHT);
    lv_obj_set_style_bg_color(tile, lv_color_hex(COLOUR_TILE), 0);
    lv_obj_set_style_border_width(tile, 0, 0);
    lv_obj_set_style_radius(tile, TILE_RADIUS, 0);
    lv_obj_set_style_pad_all(tile, TILE_PADDING, 0);
    lv_obj_set_scrollable(tile, false);
    lv_obj_set_clickable(tile, false);

    lv_obj_t *captionLabel = CreateLabel(tile, &lv_font_montserrat_14, COLOUR_MUTED, caption);
    lv_obj_align(captionLabel, LV_ALIGN_TOP_LEFT, 0, 0);

    Tile result;
    result.value = CreateLabel(tile, &lv_font_montserrat_24, COLOUR_TEXT, "--");
    lv_obj_align(result.value, LV_ALIGN_TOP_LEFT, 0, TILE_VALUE_Y);
    result.detail = CreateLabel(tile, &lv_font_montserrat_14, COLOUR_MUTED, "");
    lv_obj_align(result.detail, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    return result;
}

void Ui::Screens::CreateReadings()
{
    _readings = CreateScreen();

    lv_obj_t *title = CreateLabel(_readings, &lv_font_montserrat_14, COLOUR_TEXT, "Weather Station");
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, BAR_PADDING, BAR_PADDING);

    lv_obj_t *settingsButton = CreateButton(_readings, ICON_BUTTON_WIDTH, LV_SYMBOL_SETTINGS);
    lv_obj_align(settingsButton, LV_ALIGN_TOP_RIGHT, -2, 1);
    lv_obj_add_event_cb(settingsButton, OnSettingsClicked, LV_EVENT_CLICKED, this);

    //
    //  Status icons in a row that sizes to its content and stays right-aligned just left
    //  of the gear button, so it grows to the left as the text changes.
    //
    lv_obj_t *status = lv_obj_create(_readings);
    lv_obj_set_size(status, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(status, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(status, 0, 0);
    lv_obj_set_style_pad_all(status, 0, 0);
    lv_obj_set_style_pad_column(status, STATUS_GAP, 0);
    lv_obj_set_flex_flow(status, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(status, false);
    lv_obj_set_clickable(status, false);
    lv_obj_align(status, LV_ALIGN_TOP_RIGHT, -(ICON_BUTTON_WIDTH + 2 + (2 * STATUS_GAP)), BAR_PADDING);

    _wifi = CreateLabel(status, &lv_font_montserrat_14, COLOUR_MUTED, LV_SYMBOL_WIFI);
    _batteryIcon = CreateLabel(status, &lv_font_montserrat_14, COLOUR_TEXT, LV_SYMBOL_BATTERY_EMPTY);
    _battery = CreateLabel(status, &lv_font_montserrat_14, COLOUR_TEXT, "");

    static constexpr int32_t COLUMN_STEP = TILE_WIDTH + TILE_GAP;
    static constexpr int32_t ROW_STEP = TILE_HEIGHT + TILE_GAP;
    _temperature = CreateTile(
        _readings, TILE_LEFT, TILE_TOP,
        "Temp  \xC2\xB0"
        "C");
    _humidity = CreateTile(_readings, TILE_LEFT + COLUMN_STEP, TILE_TOP, "Humidity  %");
    _pressure = CreateTile(_readings, TILE_LEFT + (2 * COLUMN_STEP), TILE_TOP, "Baro  hPa");
    _wind = CreateTile(_readings, TILE_LEFT, TILE_TOP + ROW_STEP, "Wind  km/h");

    //
    //  The compass point sits at the right of the wind value, level with its baseline, so the
    //  detail line only needs the gust.
    //
    _windDirection = CreateLabel(lv_obj_get_parent(_wind.value), &lv_font_montserrat_14, COLOUR_TEXT, "");
    lv_obj_align(_windDirection, LV_ALIGN_TOP_RIGHT, 0, TILE_VALUE_Y + WIND_DIRECTION_OFFSET_Y);
    _rain = CreateTile(_readings, TILE_LEFT + COLUMN_STEP, TILE_TOP + ROW_STEP, "Rain  mm");
    _uv = CreateTile(_readings, TILE_LEFT + (2 * COLUMN_STEP), TILE_TOP + ROW_STEP, "UV index");

    _footer = CreateLabel(_readings, &lv_font_montserrat_14, COLOUR_MUTED, "");
    lv_obj_align(_footer, LV_ALIGN_BOTTOM_MID, 0, FOOTER_Y);
}

lv_obj_t *Ui::Screens::CreateSettingsRow(lv_obj_t *parent, const char *name)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(row, lv_color_hex(COLOUR_TILE), 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_radius(row, TILE_RADIUS, 0);
    lv_obj_set_style_pad_all(row, SETTINGS_PADDING, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(row, false);
    (void) CreateLabel(row, &lv_font_montserrat_14, COLOUR_TEXT, name);
    return row;
}

void Ui::Screens::CreateSettings()
{
    _settingsScreen = CreateScreen();

    lv_obj_t *title = CreateLabel(_settingsScreen, &lv_font_montserrat_24, COLOUR_TEXT, "Settings");
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, BAR_PADDING, 3);

    lv_obj_t *closeButton = CreateButton(_settingsScreen, CLOSE_BUTTON_WIDTH, LV_SYMBOL_CLOSE "  Close");
    lv_obj_align(closeButton, LV_ALIGN_TOP_RIGHT, -2, 1);
    lv_obj_add_event_cb(closeButton, OnCloseClicked, LV_EVENT_CLICKED, this);

    //
    //  The rows scroll vertically below the title bar.
    //
    lv_obj_t *list = lv_obj_create(_settingsScreen);
    lv_obj_set_pos(list, 0, TOP_BAR_HEIGHT + 2);
    lv_obj_set_size(list, SCREEN_WIDTH, LV_VER_RES - TOP_BAR_HEIGHT - 2);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_all(list, 4, 0);
    lv_obj_set_style_pad_row(list, SETTINGS_ROW_GAP, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);

    lv_obj_t *row = CreateSettingsRow(list, "Brightness");
    lv_obj_t *slider = lv_slider_create(row);
    lv_obj_set_width(slider, SLIDER_WIDTH);
    lv_slider_set_range(slider, BRIGHTNESS_MIN, BRIGHTNESS_MAX);
    lv_slider_set_value(slider, _settings.brightnessPercent, LV_ANIM_OFF);
    lv_obj_add_event_cb(slider, OnBrightnessChanged, LV_EVENT_VALUE_CHANGED, this);

    row = CreateSettingsRow(list, "Sample every");
    _sampleDropdown = lv_dropdown_create(row);
    lv_obj_set_width(_sampleDropdown, DROPDOWN_WIDTH);
    lv_dropdown_set_options_static(_sampleDropdown, SAMPLE_INTERVALS);
    lv_dropdown_set_selected(_sampleDropdown, _settings.sampleIntervalIndex);
    lv_obj_add_event_cb(_sampleDropdown, OnSampleIntervalChanged, LV_EVENT_VALUE_CHANGED, this);

    row = CreateSettingsRow(list, "Send every");
    _transmitDropdown = lv_dropdown_create(row);
    lv_obj_set_width(_transmitDropdown, DROPDOWN_WIDTH);
    lv_dropdown_set_options_static(_transmitDropdown, TRANSMIT_INTERVALS);
    lv_dropdown_set_selected(_transmitDropdown, _settings.transmitIntervalIndex);
    lv_obj_add_event_cb(_transmitDropdown, OnTransmitIntervalChanged, LV_EVENT_VALUE_CHANGED, this);

    row = CreateSettingsRow(list, "Screen timeout");
    (void) CreateLabel(row, &lv_font_montserrat_14, COLOUR_MUTED, "30 s");

    row = CreateSettingsRow(list, "Wi-Fi");
    (void) CreateLabel(row, &lv_font_montserrat_14, COLOUR_MUTED, "Not set up");

    row = CreateSettingsRow(list, "Firmware");
    (void) CreateLabel(row, &lv_font_montserrat_14, COLOUR_MUTED, esp_app_get_description()->version);

    lv_obj_t *note = CreateLabel(list, &lv_font_montserrat_14, COLOUR_WARNING, "Settings are not saved yet.");
    lv_obj_set_style_pad_left(note, SETTINGS_PADDING, 0);
}

void Ui::Screens::LoadScreen(lv_obj_t *screen)
{
    if (lv_screen_active() != screen)
    {
        lv_screen_load_anim(screen, LV_SCREEN_LOAD_ANIM_FADE_IN, SCREEN_FADE_MS, 0, false);
    }
}

void Ui::Screens::ShowSplash(uint32_t durationMs)
{
    lv_bar_set_value(_splashProgress, 0, LV_ANIM_OFF);
    lv_screen_load(_splash);

    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, _splashProgress);
    lv_anim_set_values(&animation, 0, PROGRESS_MAX);
    lv_anim_set_duration(&animation, durationMs);
    lv_anim_set_exec_cb(&animation, SetProgress);
    lv_anim_start(&animation);
}

void Ui::Screens::ShowReadings()
{
    //
    //  An open dropdown list lives on the top layer, so close it before leaving settings.
    //
    lv_dropdown_close(_sampleDropdown);
    lv_dropdown_close(_transmitDropdown);
    LoadScreen(_readings);
}

void Ui::Screens::Update(const Readings &readings)
{
    SetTextFormatted(_temperature.value, "%.1f\xC2\xB0", static_cast<double>(readings.temperatureC));
    SetTextFormatted(_temperature.detail, "Feels %.1f\xC2\xB0", static_cast<double>(readings.feelsLikeC));

    SetTextFormatted(_humidity.value, "%.0f%%", static_cast<double>(readings.humidityPercent));
    SetTextFormatted(_humidity.detail, "Dew %.1f\xC2\xB0", static_cast<double>(readings.dewPointC));

    SetTextFormatted(_pressure.value, "%.0f", static_cast<double>(readings.pressureHpa));
    switch (readings.pressureTrend)
    {
        case PressureTrend::Rising:
            lv_label_set_text(_pressure.detail, LV_SYMBOL_UP " Rising");
            break;
        case PressureTrend::Falling:
            lv_label_set_text(_pressure.detail, LV_SYMBOL_DOWN " Falling");
            break;
        case PressureTrend::Steady:
        default:
            lv_label_set_text(_pressure.detail, LV_SYMBOL_RIGHT " Steady");
            break;
    }

    SetTextFormatted(_wind.value, "%.0f", static_cast<double>(readings.windKmh));
    lv_label_set_text(_windDirection, CompassPoint(readings.windDirectionDegrees));
    SetTextFormatted(_wind.detail, "Gust %.0f", static_cast<double>(readings.gustKmh));

    SetTextFormatted(_rain.value, "%.1f", static_cast<double>(readings.rainTodayMm));
    SetTextFormatted(_rain.detail, "%.1f mm/h", static_cast<double>(readings.rainRateMmPerHour));

    SetTextFormatted(_uv.value, "%.1f", static_cast<double>(readings.uvIndex));
    SetTextFormatted(_uv.detail, "%.1f klx", static_cast<double>(readings.lightLux / LUX_PER_KILOLUX));

    //
    //  Battery symbol by charge: empty, 1, 2, 3 or full (each step is 20 %).
    //
    static constexpr uint8_t BATTERY_STEP = 20;
    static const char * const BATTERY_SYMBOLS[] = {LV_SYMBOL_BATTERY_EMPTY, LV_SYMBOL_BATTERY_1, LV_SYMBOL_BATTERY_2, LV_SYMBOL_BATTERY_3, LV_SYMBOL_BATTERY_FULL};
    static constexpr uint8_t LAST_SYMBOL = (sizeof(BATTERY_SYMBOLS) / sizeof(BATTERY_SYMBOLS[0])) - 1;
    uint8_t level = readings.batteryPercent / BATTERY_STEP;
    level = (level > LAST_SYMBOL) ? LAST_SYMBOL : level;
    SetTextFormatted(_batteryIcon, "%s%s", readings.charging ? LV_SYMBOL_CHARGE "  " : "", BATTERY_SYMBOLS[level]);
    SetTextFormatted(_battery, "%u%%", static_cast<unsigned>(readings.batteryPercent));
    lv_obj_set_style_text_color(_wifi, lv_color_hex(readings.wifiConnected ? COLOUR_TEXT : COLOUR_MUTED), 0);

    const uint32_t hours = readings.uptimeSeconds / SECONDS_PER_HOUR;
    const uint32_t minutes = (readings.uptimeSeconds % SECONDS_PER_HOUR) / SECONDS_PER_MINUTE;
    const uint32_t seconds = readings.uptimeSeconds % SECONDS_PER_MINUTE;
    SetTextFormatted(_footer, "%sUp %02u:%02u:%02u", readings.simulated ? "Simulated data  -  " : "", static_cast<unsigned>(hours), static_cast<unsigned>(minutes), static_cast<unsigned>(seconds));
    lv_obj_set_style_text_color(_footer, lv_color_hex(readings.simulated ? COLOUR_WARNING : COLOUR_MUTED), 0);
}

void Ui::Screens::OnSettingsClicked(lv_event_t *event)
{
    auto *self = static_cast<Screens *>(lv_event_get_user_data(event));
    LoadScreen(self->_settingsScreen);
}

void Ui::Screens::OnCloseClicked(lv_event_t *event)
{
    auto *self = static_cast<Screens *>(lv_event_get_user_data(event));
    self->ShowReadings();
}

void Ui::Screens::OnBrightnessChanged(lv_event_t *event)
{
    auto *self = static_cast<Screens *>(lv_event_get_user_data(event));
    auto *slider = static_cast<lv_obj_t *>(lv_event_get_target(event));
    self->_settings.brightnessPercent = static_cast<uint8_t>(lv_slider_get_value(slider));
    if (self->_brightnessChanged != nullptr)
    {
        self->_brightnessChanged(self->_settings.brightnessPercent, self->_context);
    }
}

void Ui::Screens::OnSampleIntervalChanged(lv_event_t *event)
{
    auto *self = static_cast<Screens *>(lv_event_get_user_data(event));
    auto *dropdown = static_cast<lv_obj_t *>(lv_event_get_target(event));
    self->_settings.sampleIntervalIndex = static_cast<uint16_t>(lv_dropdown_get_selected(dropdown));
}

void Ui::Screens::OnTransmitIntervalChanged(lv_event_t *event)
{
    auto *self = static_cast<Screens *>(lv_event_get_user_data(event));
    auto *dropdown = static_cast<lv_obj_t *>(lv_event_get_target(event));
    self->_settings.transmitIntervalIndex = static_cast<uint16_t>(lv_dropdown_get_selected(dropdown));
}
