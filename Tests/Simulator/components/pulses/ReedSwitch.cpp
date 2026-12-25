//
//  A reed switch.  See ReedSwitch.hpp.
//
#include "ReedSwitch.hpp"

#include <algorithm>

static constexpr int64_t PHASE_ONE = 1LL << 16;
static constexpr int64_t MICROHERTZ_PERIOD = 1000000000; //  Divided by mHz gives us.

//
//  The contact is closed for half of each cycle, but not for longer than this.
//
static constexpr int64_t MAX_CLOSED_US = 50000;

//
//  The contact stays open for at least this long when the rate rises during a closure.
//
static constexpr int64_t MIN_OPEN_US = 1000;

void Simulator::ReedSwitch::SetFrequency(uint32_t milliHertz, int64_t nowUs)
{
    Advance(nowUs);
    if (_steady && (_periodUs > 0))
    {
        _phase = std::clamp<int64_t>(((_nextStartUs - nowUs) * PHASE_ONE) / _periodUs, 0, PHASE_ONE);
    }
    _steady = true;
    _remaining = 0;
    _periodUs = (milliHertz == 0) ? 0 : (MICROHERTZ_PERIOD / milliHertz);
    _nextStartUs = nowUs + ((_phase * _periodUs) / PHASE_ONE);
    if (_edge > 0)
    {
        _nextStartUs = std::max(_nextStartUs, _startUs + _closedUs + MIN_OPEN_US);
    }
}

void Simulator::ReedSwitch::AddPulses(uint32_t count, uint32_t intervalUs, int64_t nowUs)
{
    Advance(nowUs);
    if (_steady || (_remaining == 0))
    {
        _nextStartUs = std::max(nowUs, _startUs + static_cast<int64_t>(intervalUs));
        _remaining = 0;
    }
    _steady = false;
    _periodUs = intervalUs;
    _remaining += count;
}

void Simulator::ReedSwitch::SetBounce(uint32_t count, uint32_t intervalUs)
{
    _bounces = (intervalUs == 0) ? 0 : count;
    _bounceUs = intervalUs;
}

void Simulator::ReedSwitch::Stop()
{
    _closed = false;
    _edge = 0;
    _remaining = 0;
    _periodUs = 0;
    _phase = PHASE_ONE;
}

int64_t Simulator::ReedSwitch::NextUs() const
{
    if (_edge > 0)
    {
        return _startUs + ((_edge < _edges) ? (static_cast<int64_t>(_edge) * _bounceUs) : _closedUs);
    }
    const bool pending = (_periodUs > 0) && (_steady || (_remaining > 0));
    return pending ? _nextStartUs : NEVER;
}

bool Simulator::ReedSwitch::Advance(int64_t nowUs)
{
    while (NextUs() <= nowUs)
    {
        if (_edge == 0)
        {
            StartClosure();
        }
        else
        {
            _closed = !_closed;
            _edge = (_edge < _edges) ? (_edge + 1) : 0;
        }
    }
    return _closed;
}

//
//  The closure's edges: open and close for each bounce, then the final opening.
//
void Simulator::ReedSwitch::StartClosure()
{
    _startUs = _nextStartUs;
    _nextStartUs = _startUs + _periodUs;
    _closedUs = std::min(MAX_CLOSED_US, _periodUs / 2);
    uint32_t bounces = _bounces;
    if (bounces > 0)
    {
        bounces = std::min(bounces, static_cast<uint32_t>((_closedUs - 1) / (2 * static_cast<int64_t>(_bounceUs))));
    }
    _edges = (2 * bounces) + 1;
    _edge = 1;
    _closed = true;
    _pulses++;
    if (!_steady)
    {
        _remaining--;
    }
}
