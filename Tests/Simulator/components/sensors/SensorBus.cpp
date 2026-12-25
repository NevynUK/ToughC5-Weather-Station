//
//  The simulated sensors as one bus.  See SensorBus.hpp.
//
#include "SensorBus.hpp"

void Simulator::SensorBus::Prepare(const Environment &environment)
{
    for (SensorModel *sensor: _sensors)
    {
        sensor->Prepare(environment);
    }
}

void Simulator::SensorBus::Commit()
{
    for (SensorModel *sensor: _sensors)
    {
        sensor->Commit();
    }
}

void Simulator::SensorBus::SetPower(bool on)
{
    if (on && !_powered)
    {
        for (SensorModel *sensor: _sensors)
        {
            sensor->Reset();
        }
    }
    _powered = on;
}

Simulator::SensorModel *Simulator::SensorBus::Find(uint8_t address) const
{
    if (_powered)
    {
        for (SensorModel *sensor: _sensors)
        {
            if (sensor->Address() == address)
            {
                return sensor;
            }
        }
    }
    return nullptr;
}
