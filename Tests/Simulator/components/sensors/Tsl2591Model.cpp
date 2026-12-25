//
//  Simulated TSL2591.  See Tsl2591Model.hpp.
//
#include "Tsl2591Model.hpp"

#include <algorithm>
#include <cmath>

static constexpr uint8_t ADDRESS = 0x29;
static constexpr uint8_t DEVICE_ID = 0x50;

//
//  The command byte: bit 7 set, then 01 for a register or 11 for a special function.
//
static constexpr uint8_t COMMAND_MASK = 0xE0;
static constexpr uint8_t COMMAND_NORMAL = 0xA0;
static constexpr uint8_t REGISTER_MASK = 0x1F;

static constexpr uint8_t REG_ENABLE = 0x00;
static constexpr uint8_t REG_CONTROL = 0x01;
static constexpr uint8_t REG_PERSIST = 0x0C;
static constexpr uint8_t REG_ID = 0x12;
static constexpr uint8_t REG_STATUS = 0x13;
static constexpr uint8_t REG_DATA = 0x14;

static constexpr uint8_t ENABLE_POWER_AND_ALS = 0x03;
static constexpr uint8_t CONTROL_RESET = 0x80;
static constexpr uint8_t STATUS_VALID = 0x01;

static constexpr int64_t INTEGRATION_STEP_US = 100000;
static constexpr float INTEGRATION_STEP_MS = 100.0F;
static constexpr std::array<float, Simulator::Tsl2591Model::GAINS> GAIN_VALUES = {1.0F, 25.0F, 428.0F, 9876.0F};
static constexpr float LUX_FACTOR = 408.0F;
static constexpr uint16_t MAX_COUNT_100_MS = 36863;
static constexpr uint16_t MAX_COUNT = 65535;

Simulator::Tsl2591Model::Tsl2591Model() : SensorModel(ADDRESS)
{
    Tsl2591Model::Prepare(Environment {});
    Tsl2591Model::Commit();
    Tsl2591Model::Reset();
}

//
//  The driver computes lux = (full - infrared)^2 / full / countsPerLux.  With no infrared the
//  steps are 1 / countsPerLux (about 4 lux at the default settings), so try a range of infrared
//  counts and keep the pair that comes nearest.
//
Simulator::Tsl2591Model::Counts Simulator::Tsl2591Model::CountsFor(float lux, size_t gain, size_t integrationTime)
{
    static constexpr uint32_t INFRARED_TRIALS = 64;

    const float countsPerLux = (static_cast<float>(integrationTime + 1) * INTEGRATION_STEP_MS * GAIN_VALUES[gain]) / LUX_FACTOR;
    const float wanted = std::max(lux, 0.0F) * countsPerLux;
    const uint16_t limit = (integrationTime == 0) ? MAX_COUNT_100_MS : MAX_COUNT;
    if (wanted >= static_cast<float>(limit))
    {
        return {.full = limit, .infrared = limit};
    }

    Counts best;
    float bestError = wanted;
    for (uint32_t trial = 0; trial < INFRARED_TRIALS; trial++)
    {
        const auto infrared = static_cast<float>(trial);
        const float full = std::round(infrared + (wanted / 2.0F) + std::sqrt((infrared * wanted) + (wanted * wanted / 4.0F)));
        if ((full < 1.0F) || (full >= static_cast<float>(limit)))
        {
            continue;
        }
        const float error = std::fabs(((full - infrared) * (full - infrared) / full) - wanted);
        if (error < bestError)
        {
            bestError = error;
            best = {.full = static_cast<uint16_t>(full), .infrared = static_cast<uint16_t>(trial)};
        }
    }
    return best;
}

void Simulator::Tsl2591Model::Prepare(const Environment &environment)
{
    for (size_t gain = 0; gain < GAINS; gain++)
    {
        for (size_t time = 0; time < INTEGRATION_TIMES; time++)
        {
            _prepared[gain][time] = CountsFor(environment.lightLux, gain, time);
        }
    }
}

void Simulator::Tsl2591Model::Commit()
{
    _current = _prepared;
}

void Simulator::Tsl2591Model::Reset()
{
    _data = {};
    _pointer = 0;
    _enable = 0;
    _control = 0;
    _persist = 0;
    _valid = false;
}

bool Simulator::Tsl2591Model::Addressed(bool /* read */, int64_t nowUs)
{
    if (((_enable & ENABLE_POWER_AND_ALS) == ENABLE_POWER_AND_ALS) && (nowUs >= _nextCycleUs))
    {
        const size_t time = std::min<size_t>(_control & 0x07, INTEGRATION_TIMES - 1);
        _data = _current[(_control >> 4) & 0x03][time];
        _valid = true;
        _nextCycleUs = nowUs + (static_cast<int64_t>(time + 1) * INTEGRATION_STEP_US);
    }
    return true;
}

void Simulator::Tsl2591Model::Write(std::span<const uint8_t> data, int64_t nowUs)
{
    if (data.empty() || ((data[0] & COMMAND_MASK) != COMMAND_NORMAL))
    {
        return;
    }
    _pointer = data[0] & REGISTER_MASK;
    uint8_t reg = _pointer;
    for (uint8_t value: data.subspan(1))
    {
        WriteRegister(reg++, value, nowUs);
    }
}

void Simulator::Tsl2591Model::Read(std::span<uint8_t> data, int64_t /* nowUs */)
{
    uint8_t reg = _pointer;
    for (uint8_t &byte: data)
    {
        byte = ReadRegister(reg++);
    }
}

//
//  Switching on, and changing the gain or time, start a new integration.
//
void Simulator::Tsl2591Model::WriteRegister(uint8_t reg, uint8_t value, int64_t nowUs)
{
    switch (reg)
    {
        case REG_ENABLE:
            {
                const bool wasOn = (_enable & ENABLE_POWER_AND_ALS) == ENABLE_POWER_AND_ALS;
                _enable = value;
                if (wasOn && ((value & ENABLE_POWER_AND_ALS) == ENABLE_POWER_AND_ALS))
                {
                    return;
                }
                break;
            }
        case REG_CONTROL:
            if ((value & CONTROL_RESET) != 0)
            {
                Reset();
                return;
            }
            _control = value;
            break;
        case REG_PERSIST:
            _persist = value;
            return;
        default:
            return;
    }
    _valid = false;
    _nextCycleUs = nowUs + (static_cast<int64_t>((_control & 0x07) + 1) * INTEGRATION_STEP_US);
}

uint8_t Simulator::Tsl2591Model::ReadRegister(uint8_t reg) const
{
    switch (reg)
    {
        case REG_ENABLE:
            return _enable;
        case REG_CONTROL:
            return _control;
        case REG_PERSIST:
            return _persist;
        case REG_ID:
            return DEVICE_ID;
        case REG_STATUS:
            return _valid ? STATUS_VALID : 0;
        case REG_DATA:
            return static_cast<uint8_t>(_data.full);
        case REG_DATA + 1:
            return static_cast<uint8_t>(_data.full >> 8);
        case REG_DATA + 2:
            return static_cast<uint8_t>(_data.infrared);
        case REG_DATA + 3:
            return static_cast<uint8_t>(_data.infrared >> 8);
        default:
            return 0;
    }
}
