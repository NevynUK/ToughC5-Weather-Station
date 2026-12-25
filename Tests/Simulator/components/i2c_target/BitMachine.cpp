//
//  The I2C target protocol.  See BitMachine.hpp.
//
#include "BitMachine.hpp"

#include <span>

static constexpr uint8_t BITS_PER_BYTE = 8;

void Simulator::BitMachine::OnChange(bool scl, bool sda, int64_t nowUs)
{
    const bool wasScl = _scl;
    const bool wasSda = _sda;
    _scl = scl;
    _sda = sda;

    if (scl && wasScl)
    {
        //
        //  SDA moving while SCL is high is a START (falling) or a STOP (rising).
        //
        if (wasSda && !sda)
        {
            OnStart(nowUs);
        }
        else if (!wasSda && sda)
        {
            FinishWrite(nowUs);
            GoIdle();
        }
    }
    else if (scl)
    {
        OnClockRise(sda);
    }
    else if (wasScl)
    {
        OnClockFall(nowUs);
    }
}

bool Simulator::BitMachine::WantsHold() const
{
    if (_state == State::Address)
    {
        return (_bits == BITS_PER_BYTE) && (_acknowledge || (_bus.Find(_shift >> 1) != nullptr));
    }
    return _state != State::Idle;
}

void Simulator::BitMachine::OnStart(int64_t nowUs)
{
    FinishWrite(nowUs);
    GoIdle();
    _state = State::Address;
}

void Simulator::BitMachine::OnClockRise(bool sda)
{
    if (_state == State::Idle)
    {
        return;
    }
    if (_state == State::Read)
    {
        if (_acknowledge)
        {
            _accepted = !sda;
        }
        return;
    }
    if (!_acknowledge && (_bits < BITS_PER_BYTE))
    {
        _shift = static_cast<uint8_t>((_shift << 1) | (sda ? 1 : 0));
        _bits++;
    }
}

//
//  SDA only changes while SCL is low, so all our outputs are set here.
//
void Simulator::BitMachine::OnClockFall(int64_t nowUs)
{
    if (_state == State::Idle)
    {
        return;
    }
    if (_acknowledge)
    {
        //
        //  End of the ninth clock.
        //
        _acknowledge = false;
        _sdaLow = false;
        _bits = 0;
        if (!_accepted)
        {
            GoIdle();
        }
        else if (_state == State::Address)
        {
            _state = _read ? State::Read : State::Write;
        }
        if (_state == State::Read)
        {
            SendNextBit(nowUs);
        }
    }
    else if (_state == State::Read)
    {
        if (_bits < BITS_PER_BYTE)
        {
            SendNextBit(nowUs);
        }
        else
        {
            _sdaLow = false;
            _acknowledge = true;
        }
    }
    else if (_bits == BITS_PER_BYTE)
    {
        OnByteReceived(nowUs);
        _acknowledge = true;
        _sdaLow = _accepted;
    }
}

void Simulator::BitMachine::OnByteReceived(int64_t nowUs)
{
    if (_state == State::Address)
    {
        _read = (_shift & 0x01) != 0;
        _sensor = _bus.Find(_shift >> 1);
        _accepted = false;
        if (_sensor != nullptr)
        {
            _transactions++;
            _accepted = _sensor->Addressed(_read, nowUs);
            if (!_accepted)
            {
                _nacks++;
            }
        }
        _length = 0;
        _position = BUFFER_BYTES;
        return;
    }
    _accepted = _length < BUFFER_BYTES;
    if (_accepted)
    {
        _buffer[_length++] = _shift;
    }
}

void Simulator::BitMachine::SendNextBit(int64_t nowUs)
{
    if (_bits == 0)
    {
        if (_position == BUFFER_BYTES)
        {
            _sensor->Read(_buffer, nowUs);
            _position = 0;
        }
        _shift = _buffer[_position++];
    }
    _sdaLow = (_shift & 0x80) == 0;
    _shift = static_cast<uint8_t>(_shift << 1);
    _bits++;
}

void Simulator::BitMachine::FinishWrite(int64_t nowUs)
{
    if ((_state == State::Write) && (_length > 0))
    {
        _sensor->Write(std::span<const uint8_t>(_buffer).first(_length), nowUs);
    }
}

void Simulator::BitMachine::GoIdle()
{
    _state = State::Idle;
    _acknowledge = false;
    _accepted = false;
    _sdaLow = false;
    _bits = 0;
    _length = 0;
}
