//
//  Simulated SHT31-D.  See Sht31Model.hpp.
//
#include "Sht31Model.hpp"

#include <algorithm>
#include <cmath>

//
//  Commands and maximum measurement times (datasheet).
//
static constexpr uint16_t MEASURE_HIGH = 0x2400;
static constexpr uint16_t MEASURE_MEDIUM = 0x240B;
static constexpr uint16_t MEASURE_LOW = 0x2416;
static constexpr uint16_t FETCH_DATA = 0xE000;
static constexpr uint16_t READ_STATUS = 0xF32D;
static constexpr uint16_t CLEAR_STATUS = 0x3041;
static constexpr uint16_t SOFT_RESET = 0x30A2;
static constexpr int64_t MEASURE_HIGH_US = 15000;
static constexpr int64_t MEASURE_MEDIUM_US = 6000;
static constexpr int64_t MEASURE_LOW_US = 4000;
static constexpr uint16_t STATUS_RESET_DETECTED = 0x0010;
static constexpr float RAW_FULL_SCALE = 65535.0F;

static uint16_t ToRaw(float fraction)
{
    return static_cast<uint16_t>(std::lround(std::clamp(fraction, 0.0F, 1.0F) * RAW_FULL_SCALE));
}

Simulator::Sht31Model::Sht31Model(uint8_t address) : SensorModel(address)
{
    Sht31Model::Prepare(Environment {});
    Sht31Model::Commit();
    Sht31Model::Reset();
}

uint8_t Simulator::Sht31Model::Crc8(std::span<const uint8_t> data)
{
    uint8_t crc = 0xFF;
    for (uint8_t byte: data)
    {
        crc ^= byte;
        for (int bit = 0; bit < 8; bit++)
        {
            const bool carry = (crc & 0x80) != 0;
            crc = static_cast<uint8_t>(crc << 1);
            if (carry)
            {
                crc ^= 0x31;
            }
        }
    }
    return crc;
}

void Simulator::Sht31Model::Prepare(const Environment &environment)
{
    const uint16_t temperature = ToRaw((environment.temperatureC + 45.0F) / 175.0F);
    const uint16_t humidity = ToRaw(environment.humidityPercent / 100.0F);
    _prepared[0] = static_cast<uint8_t>(temperature >> 8);
    _prepared[1] = static_cast<uint8_t>(temperature);
    _prepared[2] = Crc8(std::span(_prepared).subspan(0, 2));
    _prepared[3] = static_cast<uint8_t>(humidity >> 8);
    _prepared[4] = static_cast<uint8_t>(humidity);
    _prepared[5] = Crc8(std::span(_prepared).subspan(3, 2));
}

void Simulator::Sht31Model::Commit()
{
    _current = _prepared;
}

void Simulator::Sht31Model::Reset()
{
    _measuring = false;
    _outputLength = 0;
    _status = STATUS_RESET_DETECTED;
}

//
//  The sensor ignores the bus while it measures, and NACKs a read when it has no data.
//
bool Simulator::Sht31Model::Addressed(bool read, int64_t nowUs)
{
    if (_measuring && (nowUs >= _readyUs))
    {
        _measuring = false;
        _output = _current;
        _outputLength = FRAME_BYTES;
    }
    return !_measuring && (!read || (_outputLength > 0));
}

void Simulator::Sht31Model::Write(std::span<const uint8_t> data, int64_t nowUs)
{
    if (data.size() < 2)
    {
        return;
    }
    const auto command = static_cast<uint16_t>((data[0] << 8) | data[1]);
    switch (command)
    {
        case MEASURE_HIGH:
            StartMeasurement(nowUs, MEASURE_HIGH_US);
            break;
        case MEASURE_MEDIUM:
            StartMeasurement(nowUs, MEASURE_MEDIUM_US);
            break;
        case MEASURE_LOW:
            StartMeasurement(nowUs, MEASURE_LOW_US);
            break;
        case READ_STATUS:
            _output[0] = static_cast<uint8_t>(_status >> 8);
            _output[1] = static_cast<uint8_t>(_status);
            _output[2] = Crc8(std::span(_output).subspan(0, 2));
            _outputLength = 3;
            break;
        case CLEAR_STATUS:
            _status = 0;
            break;
        case SOFT_RESET:
            Reset();
            break;
        case FETCH_DATA:
        default:
            break;
    }
}

void Simulator::Sht31Model::Read(std::span<uint8_t> data, int64_t /* nowUs */)
{
    std::ranges::fill(data, 0xFF);
    std::copy_n(_output.begin(), std::min(_outputLength, data.size()), data.begin());
    _outputLength = 0;
}

void Simulator::Sht31Model::StartMeasurement(int64_t nowUs, int64_t durationUs)
{
    _measuring = true;
    _outputLength = 0;
    _readyUs = nowUs + durationUs;
}
