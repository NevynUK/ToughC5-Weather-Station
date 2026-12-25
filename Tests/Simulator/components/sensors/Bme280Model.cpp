//
//  Simulated BME280.  See Bme280Model.hpp.
//
#include "Bme280Model.hpp"

#include <algorithm>
#include <cmath>

static constexpr uint8_t REG_CALIBRATION_1 = 0x88;
static constexpr uint8_t REG_H1 = 0xA1;
static constexpr uint8_t REG_ID = 0xD0;
static constexpr uint8_t REG_RESET = 0xE0;
static constexpr uint8_t REG_CALIBRATION_2 = 0xE1;
static constexpr uint8_t REG_CONTROL_HUMIDITY = 0xF2;
static constexpr uint8_t REG_STATUS = 0xF3;
static constexpr uint8_t REG_CONTROL_MEASURE = 0xF4;
static constexpr uint8_t REG_CONFIG = 0xF5;
static constexpr uint8_t REG_DATA = 0xF7;

static constexpr uint8_t CHIP_ID = 0x60;
static constexpr uint8_t RESET_VALUE = 0xB6;
static constexpr uint8_t STATUS_MEASURING = 0x08;
static constexpr uint8_t STATUS_IMAGE_UPDATE = 0x01;
static constexpr uint8_t MODE_MASK = 0x03;
static constexpr int64_t START_UP_US = 2000;

static constexpr int32_t RAW_20_BIT_MAX = (1 << 20) - 1;
static constexpr int32_t RAW_16_BIT_MAX = (1 << 16) - 1;

//
//  Temperature and pressure constants from the worked example in Bosch's BMP280 datasheet
//  (section 3.12); the humidity ones are typical of real parts.
//
static constexpr uint16_t T1 = 27504;
static constexpr int16_t T2 = 26435;
static constexpr int16_t T3 = -1000;
static constexpr uint16_t P1 = 36477;
static constexpr int16_t P2 = -10685;
static constexpr int16_t P3 = 3024;
static constexpr int16_t P4 = 2855;
static constexpr int16_t P5 = 140;
static constexpr int16_t P6 = -7;
static constexpr int16_t P7 = 15500;
static constexpr int16_t P8 = -14600;
static constexpr int16_t P9 = 6000;
static constexpr uint8_t H1 = 75;
static constexpr int16_t H2 = 362;
static constexpr uint8_t H3 = 0;
static constexpr int16_t H4 = 315;
static constexpr int16_t H5 = 50;
static constexpr int8_t H6 = 30;

static constexpr uint8_t Low(int32_t value)
{
    return static_cast<uint8_t>(static_cast<uint32_t>(value) & 0xFFU);
}

static constexpr uint8_t High(int32_t value)
{
    return static_cast<uint8_t>((static_cast<uint32_t>(value) >> 8) & 0xFFU);
}

//
//  Registers 0x88 to 0x9F, and 0xE1 to 0xE7.  H4 and H5 share the bits of 0xE5.  Not constexpr:
//  the interrupt code reads them, and data in flash cannot be read while the cache is off.
//
static std::array<uint8_t, 24> Calibration1 = {Low(T1), High(T1), Low(T2), High(T2), Low(T3), High(T3), Low(P1), High(P1), Low(P2), High(P2), Low(P3), High(P3), Low(P4), High(P4), Low(P5), High(P5), Low(P6), High(P6), Low(P7), High(P7), Low(P8), High(P8), Low(P9), High(P9)};
static std::array<uint8_t, 7> Calibration2 = {Low(H2), High(H2), H3, static_cast<uint8_t>(H4 >> 4), static_cast<uint8_t>((H4 & 0x0F) | ((H5 & 0x0F) << 4)), static_cast<uint8_t>(H5 >> 4), static_cast<uint8_t>(H6)};

//
//  Find the raw value whose compensated result is nearest the target.  The function only
//  has to rise or fall steadily over the range.
//
template<typename Function> static int32_t FindRaw(Function compensate, int64_t target, int32_t maximum)
{
    int32_t low = 0;
    int32_t high = maximum;
    const bool rising = compensate(high) > compensate(low);
    while (low < high)
    {
        const int32_t middle = low + ((high - low) / 2);
        if ((compensate(middle) < target) == rising)
        {
            low = middle + 1;
        }
        else
        {
            high = middle;
        }
    }
    if ((low > 0) && (std::llabs(compensate(low - 1) - target) < std::llabs(compensate(low) - target)))
    {
        low--;
    }
    return low;
}

Simulator::Bme280Model::Bme280Model(uint8_t address) : SensorModel(address)
{
    Bme280Model::Prepare(Environment {});
    Bme280Model::Commit();
    Bme280Model::Reset();
}

int32_t Simulator::Bme280Model::CompensateTemperature(int32_t raw, int32_t &fineTemperature)
{
    const int32_t part1 = (((raw >> 3) - (static_cast<int32_t>(T1) << 1)) * static_cast<int32_t>(T2)) >> 11;
    const int32_t offset = (raw >> 4) - static_cast<int32_t>(T1);
    const int32_t part2 = (((offset * offset) >> 12) * static_cast<int32_t>(T3)) >> 14;
    fineTemperature = part1 + part2;
    return ((fineTemperature * 5) + 128) >> 8;
}

uint32_t Simulator::Bme280Model::CompensatePressure(int32_t raw, int32_t fineTemperature)
{
    int64_t part1 = static_cast<int64_t>(fineTemperature) - 128000;
    int64_t part2 = part1 * part1 * P6;
    part2 += (part1 * P5) * (1LL << 17);
    part2 += static_cast<int64_t>(P4) * (1LL << 35);
    part1 = ((part1 * part1 * P3) >> 8) + ((part1 * P2) * (1LL << 12));
    part1 = (((1LL << 47) + part1) * P1) >> 33;
    if (part1 == 0)
    {
        return 0;
    }
    int64_t pressure = 1048576 - raw;
    pressure = (((pressure * (1LL << 31)) - part2) * 3125) / part1;
    part1 = (static_cast<int64_t>(P9) * (pressure >> 13) * (pressure >> 13)) >> 25;
    part2 = (static_cast<int64_t>(P8) * pressure) >> 19;
    pressure = ((pressure + part1 + part2) >> 8) + (static_cast<int64_t>(P7) * 16);
    //
    //  Raw values that no sensor returns, tried by the search, can give a negative pressure.
    //
    return static_cast<uint32_t>(std::max<int64_t>(pressure, 0));
}

uint32_t Simulator::Bme280Model::CompensateHumidity(int32_t raw, int32_t fineTemperature)
{
    //
    //  64-bit where the datasheet uses 32: the search tries raw values no sensor returns,
    //  which would overflow.
    //
    const int64_t offset = static_cast<int64_t>(fineTemperature) - 76800;
    const int64_t scaled = ((static_cast<int64_t>(raw) << 14) - (static_cast<int64_t>(H4) << 20) - (static_cast<int64_t>(H5) * offset) + 16384) >> 15;
    const int64_t gain = ((((((offset * H6) >> 10) * (((offset * H3) >> 11) + 32768)) >> 10) + 2097152) * H2 + 8192) >> 14;
    int64_t humidity = scaled * gain;
    humidity -= ((((humidity >> 15) * (humidity >> 15)) >> 7) * H1) >> 4;
    humidity = std::clamp<int64_t>(humidity, 0, 419430400);
    return static_cast<uint32_t>(humidity >> 12);
}

void Simulator::Bme280Model::Prepare(const Environment &environment)
{
    //
    //  Pressure and humidity are compensated with the fine temperature that the raw
    //  temperature gives, so that comes first.
    //
    int32_t fine = 0;
    const int32_t temperature = FindRaw([&fine](int32_t raw) -> int64_t { return CompensateTemperature(raw, fine); }, std::llround(environment.temperatureC * 100.0F), RAW_20_BIT_MAX);
    (void) CompensateTemperature(temperature, fine);
    const int32_t pressure = FindRaw([fine](int32_t raw) -> int64_t { return CompensatePressure(raw, fine); }, std::llround(environment.pressureHpa * 25600.0), RAW_20_BIT_MAX);
    const int32_t humidity = FindRaw([fine](int32_t raw) -> int64_t { return CompensateHumidity(raw, fine); }, std::llround(environment.humidityPercent * 1024.0F), RAW_16_BIT_MAX);

    _prepared = {static_cast<uint8_t>(pressure >> 12), static_cast<uint8_t>(pressure >> 4), static_cast<uint8_t>((pressure & 0x0F) << 4), static_cast<uint8_t>(temperature >> 12), static_cast<uint8_t>(temperature >> 4), static_cast<uint8_t>((temperature & 0x0F) << 4),
                 static_cast<uint8_t>(humidity >> 8),  static_cast<uint8_t>(humidity)};
}

void Simulator::Bme280Model::Commit()
{
    _current = _prepared;
}

void Simulator::Bme280Model::Reset()
{
    _data = {0x80, 0x00, 0x00, 0x80, 0x00, 0x00, 0x80, 0x00};
    _pointer = 0;
    _controlHumidity = 0;
    _activeControlHumidity = 0;
    _controlMeasure = 0;
    _config = 0;
    _measuring = false;
    _starting = false;
}

bool Simulator::Bme280Model::Addressed(bool /* read */, int64_t nowUs)
{
    Update(nowUs);
    return true;
}

void Simulator::Bme280Model::Update(int64_t nowUs)
{
    if (_starting && (nowUs >= _startedUs))
    {
        _starting = false;
    }
    if (_measuring && (nowUs >= _measureReadyUs))
    {
        _measuring = false;
        _data = _current;
        _controlMeasure &= static_cast<uint8_t>(~MODE_MASK);
    }
    else if ((_controlMeasure & MODE_MASK) == MODE_MASK)
    {
        _data = _current;
    }
}

//
//  A write is a list of register and value pairs.  A register address with no value after it
//  sets where the next read starts.
//
void Simulator::Bme280Model::Write(std::span<const uint8_t> data, int64_t nowUs)
{
    for (size_t index = 0; index < data.size(); index += 2)
    {
        _pointer = data[index];
        if ((index + 1) < data.size())
        {
            WriteRegister(_pointer, data[index + 1], nowUs);
        }
    }
}

void Simulator::Bme280Model::Read(std::span<uint8_t> data, int64_t /* nowUs */)
{
    uint8_t reg = _pointer;
    for (uint8_t &byte: data)
    {
        byte = ReadRegister(reg++);
    }
}

void Simulator::Bme280Model::WriteRegister(uint8_t reg, uint8_t value, int64_t nowUs)
{
    switch (reg)
    {
        case REG_RESET:
            if (value == RESET_VALUE)
            {
                Reset();
                _starting = true;
                _startedUs = nowUs + START_UP_US;
            }
            break;
        case REG_CONTROL_HUMIDITY:
            _controlHumidity = value & 0x07;
            break;
        case REG_CONTROL_MEASURE:
            {
                _controlMeasure = value;
                _activeControlHumidity = _controlHumidity;
                const uint8_t mode = value & MODE_MASK;
                _measuring = (mode == 1) || (mode == 2);
                if (_measuring)
                {
                    _measureReadyUs = nowUs + MeasurementTimeUs();
                }
                break;
            }
        case REG_CONFIG:
            _config = value;
            break;
        default:
            break;
    }
}

uint8_t Simulator::Bme280Model::ReadRegister(uint8_t reg) const
{
    if ((reg >= REG_CALIBRATION_1) && (reg < (REG_CALIBRATION_1 + Calibration1.size())))
    {
        return Calibration1[reg - REG_CALIBRATION_1];
    }
    if ((reg >= REG_CALIBRATION_2) && (reg < (REG_CALIBRATION_2 + Calibration2.size())))
    {
        return Calibration2[reg - REG_CALIBRATION_2];
    }
    if ((reg >= REG_DATA) && (reg < (REG_DATA + DATA_BYTES)))
    {
        return _data[reg - REG_DATA];
    }
    switch (reg)
    {
        case REG_H1:
            return H1;
        case REG_ID:
            return CHIP_ID;
        case REG_CONTROL_HUMIDITY:
            return _controlHumidity;
        case REG_STATUS:
            return static_cast<uint8_t>((_measuring ? STATUS_MEASURING : 0) | (_starting ? STATUS_IMAGE_UPDATE : 0));
        case REG_CONTROL_MEASURE:
            return _controlMeasure;
        case REG_CONFIG:
            return _config;
        default:
            return 0;
    }
}

//
//  The datasheet's maximum measurement time, from the oversampling settings.
//
int64_t Simulator::Bme280Model::MeasurementTimeUs() const
{
    const auto samples = [](uint8_t setting) -> int64_t { return (setting == 0) ? 0 : (1LL << (std::min<uint8_t>(setting, 5) - 1)); };
    const int64_t temperature = samples((_controlMeasure >> 5) & 0x07);
    const int64_t pressure = samples((_controlMeasure >> 2) & 0x07);
    const int64_t humidity = samples(_activeControlHumidity);
    int64_t duration = 1250 + (2300 * temperature);
    if (pressure > 0)
    {
        duration += (2300 * pressure) + 575;
    }
    if (humidity > 0)
    {
        duration += (2300 * humidity) + 575;
    }
    return duration;
}
