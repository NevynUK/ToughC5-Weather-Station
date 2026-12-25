//
//  The simulated sensors as one I2C bus, with their switched supply.
//
//  Finds the sensor for an address.  With the supply off nothing answers, and switching it on
//  puts every sensor in its power-on state, as on the station's switched rail.
//
#pragma once

#include "Ads1115Model.hpp"
#include "Bme280Model.hpp"
#include "Sht31Model.hpp"
#include "Tsl2591Model.hpp"

#include <array>

namespace Simulator
{

    class SensorBus
    {
    public:
        //
        //  Prepare() is slow; Commit() and the rest are short.  See SensorModel.hpp.
        //
        void Prepare(const Environment &environment);
        void Commit();
        void SetPower(bool on);

        [[nodiscard]] bool IsPowered() const
        {
            return _powered;
        }

        //
        //  The sensor at an address, or nullptr if there is none or the supply is off.
        //
        [[nodiscard]] SensorModel *Find(uint8_t address) const;

    private:
        Sht31Model _sht31;
        Bme280Model _bme280;
        Tsl2591Model _tsl2591;
        Ads1115Model _ads1115;
        std::array<SensorModel *, 4> _sensors = {&_sht31, &_bme280, &_tsl2591, &_ads1115};
        bool _powered = false;
    };

} // namespace Simulator
