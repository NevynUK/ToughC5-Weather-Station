//
//  Display demonstration.  See DisplayDemo.hpp.
//
#include "DisplayDemo.hpp"

#include "Board.hpp"
#include "Display.hpp"
#include "Readings.hpp"
#include "Screens.hpp"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <cinttypes>
#include <cmath>
#include <cstdint>

static const char *TAG = "DisplayDemo";

static constexpr uint32_t SPLASH_MS = 15000;
static constexpr uint32_t SCREEN_TIMEOUT_MS = 30000;
static constexpr uint32_t UPDATE_INTERVAL_MS = 2000;
static constexpr uint32_t LOOP_INTERVAL_MS = 50;
static constexpr int64_t US_PER_MS = 1000;
static constexpr int64_t US_PER_S = 1000000;

namespace
{

    enum class State : uint8_t { Splash, Active, Asleep };

    //
    //  Plausible readings that drift slowly: each quantity follows a sine wave of its own
    //  period plus a little noise.
    //
    class Simulator
    {
    public:
        Ui::Readings Next(int64_t nowUs)
        {
            static constexpr float TWO_PI = 6.2831853F;
            const float seconds = static_cast<float>(nowUs) / static_cast<float>(US_PER_S);
            const auto wave = [&](float periodSeconds, float phase) { return std::sin((TWO_PI * seconds / periodSeconds) + phase); };

            Ui::Readings readings;
            readings.simulated = true;
            readings.uptimeSeconds = static_cast<uint32_t>(nowUs / US_PER_S);

            readings.temperatureC = 17.5F + (3.0F * wave(600.0F, 0.0F)) + Noise(0.1F);
            readings.humidityPercent = 62.0F - (10.0F * wave(600.0F, 0.0F)) + Noise(0.5F);
            readings.dewPointC = DewPoint(readings.temperatureC, readings.humidityPercent);

            readings.pressureHpa = 1013.0F + (6.0F * wave(1800.0F, 1.0F)) + Noise(0.1F);
            const float pressureSlope = std::cos((TWO_PI * seconds / 1800.0F) + 1.0F);
            readings.pressureTrend = Ui::PressureTrend::Steady;
            if (pressureSlope > 0.3F)
            {
                readings.pressureTrend = Ui::PressureTrend::Rising;
            }
            else if (pressureSlope < -0.3F)
            {
                readings.pressureTrend = Ui::PressureTrend::Falling;
            }

            readings.windKmh = std::fmax(0.0F, 12.0F + (6.0F * wave(240.0F, 2.0F)) + Noise(2.0F));
            readings.gustKmh = readings.windKmh + 4.0F + std::fabs(Noise(6.0F));
            readings.windDirectionDegrees = static_cast<uint16_t>(static_cast<int32_t>(225.0F + (40.0F * wave(900.0F, 0.5F)) + Noise(10.0F)) % 360);

            //
            //  Rain falls in showers: whenever the wave is above 0.6.
            //
            const float shower = wave(420.0F, 3.0F);
            readings.rainRateMmPerHour = (shower > 0.6F) ? (shower - 0.6F) * 10.0F : 0.0F;
            _rainTodayMm += readings.rainRateMmPerHour * static_cast<float>(UPDATE_INTERVAL_MS) / 3600000.0F;
            readings.rainTodayMm = _rainTodayMm;

            readings.feelsLikeC = readings.temperatureC - (0.1F * readings.windKmh);
            readings.uvIndex = std::fmax(0.0F, 3.5F + (3.0F * wave(300.0F, 0.0F)));
            readings.lightLux = std::fmax(0.0F, 25000.0F + (20000.0F * wave(300.0F, 0.0F)) + Noise(500.0F));

            readings.batteryPercent = static_cast<uint8_t>(76.0F + (20.0F * wave(1200.0F, 0.0F)));
            readings.charging = wave(1200.0F, 0.0F + (TWO_PI / 4.0F)) > 0.0F;
            readings.wifiConnected = wave(180.0F, 0.0F) > -0.8F;
            return readings;
        }

    private:
        //
        //  Uniform noise in [-amplitude, amplitude].
        //
        static float Noise(float amplitude)
        {
            const float unit = static_cast<float>(esp_random()) / static_cast<float>(UINT32_MAX);
            return amplitude * ((2.0F * unit) - 1.0F);
        }

        //
        //  Magnus formula.
        //
        static float DewPoint(float temperatureC, float humidityPercent)
        {
            static constexpr float A = 17.62F;
            static constexpr float B = 243.12F;
            const float gamma = std::log(humidityPercent / 100.0F) + (A * temperatureC / (B + temperatureC));
            return B * gamma / (A - gamma);
        }

        float _rainTodayMm = 0.4F;
    };

} // namespace

static void BrightnessChanged(uint8_t percent, void *context)
{
    static_cast<Ui::Display *>(context)->SetBrightness(percent);
}

void DisplayDemo::Run()
{
    static Board::ToughC5 board;
    static Ui::Display display;
    static Ui::Screens screens;
    static Simulator simulator;

    if (board.Initialise() != ESP_OK)
    {
        ESP_LOGE(TAG, "Board initialisation failed");
        return;
    }
    if (display.Start(board) != ESP_OK)
    {
        ESP_LOGE(TAG, "Display start failed");
        return;
    }

    const Ui::Settings settings;
    if (!Ui::Display::Lock())
    {
        return;
    }
    screens.Create(settings, BrightnessChanged, &display);
    display.SetBrightness(settings.brightnessPercent);
    screens.Update(simulator.Next(esp_timer_get_time()));
    screens.ShowSplash(SPLASH_MS);
    display.Wake();
    Ui::Display::Unlock();

    const int64_t splashStartUs = esp_timer_get_time();
    int64_t lastUpdateUs = splashStartUs;
    State state = State::Splash;
    ESP_LOGI(TAG, "Splash screen for %" PRIu32 " s", SPLASH_MS / 1000);

    for (;;)
    {
        vTaskDelay(pdMS_TO_TICKS(LOOP_INTERVAL_MS));
        const int64_t nowUs = esp_timer_get_time();
        if (!Ui::Display::Lock())
        {
            continue;
        }

        switch (state)
        {
            case State::Splash:
                if ((nowUs - splashStartUs) >= (static_cast<int64_t>(SPLASH_MS) * US_PER_MS))
                {
                    screens.ShowReadings();
                    display.NoteActivity();
                    state = State::Active;
                    ESP_LOGI(TAG, "Readings screen");
                }
                break;

            case State::Active:
                if (display.InactiveMs() >= SCREEN_TIMEOUT_MS)
                {
                    screens.ShowReadings();
                    display.Sleep();
                    state = State::Asleep;
                }
                break;

            case State::Asleep:
                if (display.WakeRequested())
                {
                    display.Wake();
                    state = State::Active;
                }
                break;
        }

        if ((nowUs - lastUpdateUs) >= (static_cast<int64_t>(UPDATE_INTERVAL_MS) * US_PER_MS))
        {
            lastUpdateUs = nowUs;
            screens.Update(simulator.Next(nowUs));
        }
        Ui::Display::Unlock();
    }
}
