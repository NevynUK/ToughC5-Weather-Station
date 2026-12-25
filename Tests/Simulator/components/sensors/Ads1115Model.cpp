//
//  Simulated ADS1115.  See Ads1115Model.hpp.
//
#include "Ads1115Model.hpp"

#include <algorithm>
#include <cmath>

static constexpr uint8_t REG_CONVERSION = 0;
static constexpr uint8_t REG_CONFIG = 1;
static constexpr uint8_t REG_THRESHOLD_LOW = 2;

static constexpr uint16_t CONFIG_DEFAULT = 0x8583;
static constexpr uint16_t CONFIG_START = 0x8000;
static constexpr uint16_t CONFIG_SINGLE_SHOT = 0x0100;

//
//  ML8511: about 1.0 V with no UV, rising linearly to about 2.8 V at 15 mW/cm2 (datasheet).
//
static constexpr float ML8511_ZERO_V = 1.0F;
static constexpr float ML8511_V_PER_MW = 1.8F / 15.0F;

//
//  Seen on the unwired inputs of the bench ADS1115 (Plan.md Phase 0).
//
static constexpr float UNWIRED_V = 0.59F;

//
//  Not constexpr: the interrupt code reads these tables, and data in flash cannot be read
//  while the cache is off.
//
static std::array<int32_t, 8> FullScaleMicrovolts = {6144000, 4096000, 2048000, 1024000, 512000, 256000, 256000, 256000};
static std::array<uint16_t, 8> SamplesPerSecond = {8, 16, 32, 64, 128, 250, 475, 860};

Simulator::Ads1115Model::Ads1115Model(uint8_t address) : SensorModel(address)
{
    Ads1115Model::Prepare(Environment {});
    Ads1115Model::Commit();
    Ads1115Model::Reset();
}

//
//  An input cannot go outside the supply rails.
//
void Simulator::Ads1115Model::Prepare(const Environment &environment)
{
    const float supply = std::max(environment.supplyVolts, 0.0F);
    const auto microvolts = [supply](float volts) { return static_cast<int32_t>(std::lround(std::clamp(volts, 0.0F, supply) * 1000000.0F)); };
    _preparedMicrovolts = {microvolts(environment.vaneVolts), microvolts(ML8511_ZERO_V + (environment.uvMwPerCm2 * ML8511_V_PER_MW)), microvolts(supply), microvolts(UNWIRED_V)};
}

void Simulator::Ads1115Model::Commit()
{
    _microvolts = _preparedMicrovolts;
}

void Simulator::Ads1115Model::Reset()
{
    _pointer = 0;
    _conversion = 0;
    _config = CONFIG_DEFAULT;
    _thresholdLow = 0x8000;
    _thresholdHigh = 0x7FFF;
    _converting = false;
}

bool Simulator::Ads1115Model::Addressed(bool /* read */, int64_t nowUs)
{
    if (_converting && (nowUs >= _readyUs))
    {
        _conversion = Convert();
        _converting = (_config & CONFIG_SINGLE_SHOT) == 0;
        _readyUs = nowUs + ConversionTimeUs();
    }
    return true;
}

void Simulator::Ads1115Model::Write(std::span<const uint8_t> data, int64_t nowUs)
{
    if (data.empty())
    {
        return;
    }
    _pointer = data[0] & 0x03;
    if (data.size() < 3)
    {
        return;
    }
    const auto value = static_cast<uint16_t>((data[1] << 8) | data[2]);
    if (_pointer == REG_CONFIG)
    {
        _config = value;
        const bool continuous = (value & CONFIG_SINGLE_SHOT) == 0;
        if (continuous || (!_converting && ((value & CONFIG_START) != 0)))
        {
            _converting = true;
            _readyUs = nowUs + ConversionTimeUs();
        }
    }
    else if (_pointer == REG_THRESHOLD_LOW)
    {
        _thresholdLow = value;
    }
    else if (_pointer != REG_CONVERSION)
    {
        _thresholdHigh = value;
    }
}

void Simulator::Ads1115Model::Read(std::span<uint8_t> data, int64_t /* nowUs */)
{
    uint16_t value = _thresholdHigh;
    if (_pointer == REG_CONVERSION)
    {
        value = _conversion;
    }
    else if (_pointer == REG_CONFIG)
    {
        //
        //  The top bit reads 1 when no conversion is running.
        //
        value = static_cast<uint16_t>((_config & ~CONFIG_START) | (_converting ? 0 : CONFIG_START));
    }
    else if (_pointer == REG_THRESHOLD_LOW)
    {
        value = _thresholdLow;
    }
    for (size_t index = 0; index < data.size(); index++)
    {
        data[index] = static_cast<uint8_t>(((index % 2) == 0) ? (value >> 8) : value);
    }
}

uint16_t Simulator::Ads1115Model::Convert() const
{
    const uint32_t mux = (_config >> 12) & 0x07;
    int64_t microvolts = 0;
    if (mux >= 4)
    {
        microvolts = _microvolts[mux - 4];
    }
    else if (mux == 0)
    {
        microvolts = _microvolts[0] - _microvolts[1];
    }
    else
    {
        microvolts = _microvolts[mux - 1] - _microvolts[3];
    }
    const int32_t fullScale = FullScaleMicrovolts[(_config >> 9) & 0x07];
    const int64_t counts = (microvolts * 32768) / fullScale;
    return static_cast<uint16_t>(std::clamp<int64_t>(counts, INT16_MIN, INT16_MAX));
}

int64_t Simulator::Ads1115Model::ConversionTimeUs() const
{
    return 1000000 / SamplesPerSecond[(_config >> 5) & 0x07];
}
