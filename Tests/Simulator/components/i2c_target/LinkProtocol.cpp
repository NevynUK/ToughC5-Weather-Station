//
//  I2C transactions over a serial line.  See LinkProtocol.hpp.
//
#include "LinkProtocol.hpp"

#include "Sht31Model.hpp"

#include <algorithm>

static constexpr uint8_t REQUEST_START = 0xA5;
static constexpr uint8_t REPLY_START = 0x5A;
static constexpr uint8_t FLAG_POWER = 0x01;
static constexpr uint8_t FLAG_TRANSACTION = 0x02;
static constexpr size_t HEADER_BYTES = 11;
static constexpr size_t TIME_OFFSET = 3;
static constexpr size_t TIME_BYTES = 8;

bool Simulator::LinkProtocol::Receive(uint8_t byte)
{
    switch (_state)
    {
        case State::Start:
            if (byte == REQUEST_START)
            {
                _state = State::Length;
            }
            break;
        case State::Length:
            _length = byte;
            _received = 0;
            _state = (byte >= HEADER_BYTES) ? State::Body : State::Start;
            break;
        case State::Body:
            _request[_received++] = byte;
            if (_received == _length)
            {
                _state = State::Check;
            }
            break;
        case State::Check:
            _state = State::Start;
            return byte == Sht31Model::Crc8(std::span(_request).first(_length));
    }
    return false;
}

std::span<const uint8_t> Simulator::LinkProtocol::Answer()
{
    const uint8_t flags = _request[0];
    const size_t readLength = std::min<size_t>(_request[2], MAX_BODY_BYTES - 1);
    uint64_t nowUs = 0;
    for (size_t index = 0; index < TIME_BYTES; index++)
    {
        nowUs |= static_cast<uint64_t>(_request[TIME_OFFSET + index]) << (8 * index);
    }

    _bus.SetPower((flags & FLAG_POWER) != 0);
    bool acknowledged = false;
    if ((flags & FLAG_TRANSACTION) != 0)
    {
        SensorModel *sensor = _bus.Find(_request[1]);
        if (sensor != nullptr)
        {
            const auto write = std::span<const uint8_t>(_request).subspan(HEADER_BYTES, _length - HEADER_BYTES);
            acknowledged = Transact(*sensor, write, std::span(_reply).subspan(3, readLength), static_cast<int64_t>(nowUs));
            _transactions++;
            if (!acknowledged)
            {
                _nacks++;
            }
        }
    }

    const size_t bodyLength = 1 + (acknowledged ? readLength : 0);
    _reply[0] = REPLY_START;
    _reply[1] = static_cast<uint8_t>(bodyLength);
    _reply[2] = acknowledged ? 1 : 0;
    _reply[2 + bodyLength] = Sht31Model::Crc8(std::span(_reply).subspan(2, bodyLength));
    return std::span<const uint8_t>(_reply).first(bodyLength + 3);
}

//
//  A write, a read, a write then a read after a repeated START, or neither: a probe.
//
bool Simulator::LinkProtocol::Transact(SensorModel &sensor, std::span<const uint8_t> write, std::span<uint8_t> read, int64_t nowUs)
{
    if (!write.empty() || read.empty())
    {
        if (!sensor.Addressed(false, nowUs))
        {
            return false;
        }
        if (!write.empty())
        {
            sensor.Write(write, nowUs);
        }
    }
    if (!read.empty())
    {
        if (!sensor.Addressed(true, nowUs))
        {
            return false;
        }
        sensor.Read(read, nowUs);
    }
    return true;
}
