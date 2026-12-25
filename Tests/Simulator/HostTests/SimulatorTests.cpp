//
//  Unit tests of the sensor models, the I2C bit machine and the link protocol.
//
//  The bit machine is driven by a simple I2C controller that moves SCL and SDA as the station
//  would, so a passing test shows the protocol is right, not that the interrupt is fast enough.
//
#include "BitMachine.hpp"
#include "LinkProtocol.hpp"

#include <cmath>
#include <cstdio>
#include <vector>

static int Failures = 0;
static int Checks = 0;

static void Check(bool passed, const char *what, double got = 0.0, double wanted = 0.0)
{
    Checks++;
    if (!passed)
    {
        Failures++;
        std::printf("FAIL: %s (got %g, wanted %g)\n", what, got, wanted);
    }
}

static void Near(double got, double wanted, double tolerance, const char *what)
{
    Check(std::fabs(got - wanted) <= tolerance, what, got, wanted);
}

//
//  An I2C controller on an open-drain bus with the bit machine as the only target.
//
class Controller
{
public:
    explicit Controller(Simulator::SensorBus &bus) : _machine(bus)
    {
    }

    //
    //  A write, then a read after a repeated START.  Returns false on a NACK.
    //
    bool Transfer(uint8_t address, const std::vector<uint8_t> &write, std::vector<uint8_t> &read)
    {
        bool acknowledged = true;
        if (!write.empty() || read.empty())
        {
            Start();
            acknowledged = SendByte(static_cast<uint8_t>(address << 1));
            for (size_t index = 0; acknowledged && (index < write.size()); index++)
            {
                acknowledged = SendByte(write[index]);
            }
        }
        if (acknowledged && !read.empty())
        {
            Start();
            acknowledged = SendByte(static_cast<uint8_t>((address << 1) | 1));
            for (size_t index = 0; acknowledged && (index < read.size()); index++)
            {
                read[index] = ReadByte(index + 1 < read.size());
            }
        }
        Stop();
        return acknowledged;
    }

    void Wait(int64_t us)
    {
        _nowUs += us;
    }

    [[nodiscard]] bool WantsHold() const
    {
        return _machine.WantsHold();
    }

    void Start()
    {
        Sda(true);
        Scl(true);
        Sda(false);
        Scl(false);
    }

    void Stop()
    {
        Sda(false);
        Scl(true);
        Sda(true);
    }

    bool SendByte(uint8_t byte)
    {
        for (int bit = 7; bit >= 0; bit--)
        {
            Sda(((byte >> bit) & 1) != 0);
            Scl(true);
            Scl(false);
        }
        Sda(true);
        Scl(true);
        const bool acknowledged = !Line();
        Scl(false);
        return acknowledged;
    }

private:
    uint8_t ReadByte(bool more)
    {
        uint8_t byte = 0;
        Sda(true);
        for (int bit = 0; bit < 8; bit++)
        {
            Scl(true);
            byte = static_cast<uint8_t>((byte << 1) | (Line() ? 1 : 0));
            Scl(false);
        }
        Sda(!more);
        Scl(true);
        Scl(false);
        Sda(true);
        return byte;
    }

    [[nodiscard]] bool Line() const
    {
        return _sda && !_machine.SdaLow();
    }

    void Sda(bool level)
    {
        _sda = level;
        Update();
    }

    void Scl(bool level)
    {
        _scl = level;
        Update();
    }

    //
    //  The machine's own output changes the line, which is another interrupt on hardware.
    //
    void Update()
    {
        _nowUs += 5;
        _machine.OnChange(_scl, Line(), _nowUs);
        _machine.OnChange(_scl, Line(), _nowUs);
    }

    Simulator::BitMachine _machine;
    bool _scl = true;
    bool _sda = true;
    int64_t _nowUs = 0;
};

static void Load(Simulator::SensorBus &bus, const Simulator::Environment &environment)
{
    bus.Prepare(environment);
    bus.Commit();
    bus.SetPower(true);
}

static void TestReferenceValues()
{
    const uint8_t crcExample[] = {0xBE, 0xEF};
    Check(Simulator::Sht31Model::Crc8(crcExample) == 0x92, "SHT31 datasheet CRC example");

    //
    //  The worked example in the BMP280 datasheet, section 3.12.
    //
    int32_t fine = 0;
    Near(Simulator::Bme280Model::CompensateTemperature(519888, fine), 2508, 0, "BMP280 datasheet temperature");
    Near(fine, 128422, 1, "BMP280 datasheet fine temperature");
    Near(Simulator::Bme280Model::CompensatePressure(415148, fine) / 256.0, 100653.27, 0.5, "BMP280 datasheet pressure");
}

static void TestSht31()
{
    Simulator::SensorBus bus;
    Load(bus, {.temperatureC = -12.34F, .humidityPercent = 87.6F});
    Controller controller(bus);
    std::vector<uint8_t> none;
    std::vector<uint8_t> data(6);

    Check(!controller.Transfer(0x44, {}, data), "SHT31 NACKs a read with no data");
    Check(controller.Transfer(0x44, {0x24, 0x00}, none), "SHT31 takes a measurement command");
    Check(!controller.Transfer(0x44, {0xE0, 0x00}, data), "SHT31 NACKs while measuring");
    controller.Wait(16000);
    Check(controller.Transfer(0x44, {0xE0, 0x00}, data), "SHT31 returns data");
    Near((((data[0] << 8) | data[1]) * 175.0 / 65535.0) - 45.0, -12.34, 0.002, "SHT31 temperature");
    Near(((data[3] << 8) | data[4]) * 100.0 / 65535.0, 87.6, 0.001, "SHT31 humidity");
    Check(Simulator::Sht31Model::Crc8(std::span(data).subspan(0, 2)) == data[2], "SHT31 temperature CRC");
    Check(Simulator::Sht31Model::Crc8(std::span(data).subspan(3, 2)) == data[5], "SHT31 humidity CRC");
}

static void TestBme280()
{
    for (const float temperature: {-20.0F, 0.0F, 21.7F, 45.0F})
    {
        for (const float pressure: {950.0F, 1013.2F, 1045.0F})
        {
            for (const float humidity: {5.0F, 37.4F, 98.0F})
            {
                Simulator::SensorBus bus;
                Load(bus, {.temperatureC = temperature, .humidityPercent = humidity, .pressureHpa = pressure});
                Controller controller(bus);
                std::vector<uint8_t> none;
                std::vector<uint8_t> id(1);
                std::vector<uint8_t> status(2);
                std::vector<uint8_t> data(8);
                Check(controller.Transfer(0x77, {0xD0}, id) && (id[0] == 0x60), "BME280 chip ID", id[0], 0x60);
                controller.Transfer(0x77, {0xF2, 0x03}, none);
                controller.Transfer(0x77, {0xF4, 0x6D}, none);
                controller.Transfer(0x77, {0xF3, 0xF4}, status);
                Check(((status[0] & 0x08) != 0) && ((status[1] & 0x03) == 1), "BME280 is measuring");
                controller.Wait(60000);
                controller.Transfer(0x77, {0xF3, 0xF4}, status);
                Check(((status[0] & 0x08) == 0) && ((status[1] & 0x03) == 0), "BME280 has finished");
                controller.Transfer(0x77, {0xF7}, data);
                int32_t fine = 0;
                Near(Simulator::Bme280Model::CompensateTemperature((data[3] << 12) | (data[4] << 4) | (data[5] >> 4), fine) / 100.0, temperature, 0.0101, "BME280 temperature");
                Near(Simulator::Bme280Model::CompensatePressure((data[0] << 12) | (data[1] << 4) | (data[2] >> 4), fine) / 25600.0, pressure, 0.002, "BME280 pressure");
                Near(Simulator::Bme280Model::CompensateHumidity((data[6] << 8) | data[7], fine) / 1024.0, humidity, 0.02, "BME280 humidity");
            }
        }
    }
}

static void TestTsl2591()
{
    for (const float lux: {0.0F, 20.0F, 101.7F, 183.3F, 5000.0F, 80000.0F})
    {
        const Simulator::Tsl2591Model::Counts counts = Simulator::Tsl2591Model::CountsFor(lux, 0, 0);
        const double full = counts.full;
        const double difference = full - counts.infrared;
        const double got = (counts.full == 0) ? 0.0 : (difference * difference / full / (100.0 / 408.0));
        Near(got, lux, std::max(0.1, lux * 0.001), "TSL2591 lux at the default gain");
    }

    Simulator::SensorBus bus;
    Load(bus, {.lightLux = 101.7F});
    Controller controller(bus);
    std::vector<uint8_t> none;
    std::vector<uint8_t> status(1);
    controller.Transfer(0x29, {0xA0, 0x03}, none);
    controller.Transfer(0x29, {0xB3}, status);
    Check((status[0] & 1) == 0, "TSL2591 has no data at first");
    controller.Wait(101000);
    controller.Transfer(0x29, {0xB3}, status);
    Check((status[0] & 1) == 1, "TSL2591 has data after the integration time");
}

static void TestAds1115()
{
    Simulator::SensorBus bus;
    Load(bus, {.uvMwPerCm2 = 5.0F, .vaneVolts = 0.27F, .supplyVolts = 3.3F});
    Controller controller(bus);
    std::vector<uint8_t> none;
    const double wanted[] = {0.27, 1.6, 3.3, 0.59};
    for (uint8_t input = 0; input < 4; input++)
    {
        std::vector<uint8_t> data(2);
        controller.Transfer(0x48, {0x01, static_cast<uint8_t>(0xC3 | (input << 4)), 0x83}, none);
        controller.Transfer(0x48, {0x01}, data);
        Check((data[0] & 0x80) == 0, "ADS1115 is converting");
        controller.Wait(8000);
        controller.Transfer(0x48, {0x01}, data);
        Check((data[0] & 0x80) != 0, "ADS1115 has finished");
        controller.Transfer(0x48, {0x00}, data);
        Near(static_cast<int16_t>((data[0] << 8) | data[1]) * 4.096 / 32768.0, wanted[input], 0.0002, "ADS1115 volts");
    }
}

static void TestBus()
{
    Simulator::SensorBus bus;
    Load(bus, {});
    Controller controller(bus);
    std::vector<uint8_t> none;
    std::vector<uint8_t> id(1);

    for (uint8_t address = 0x08; address < 0x78; address++)
    {
        const bool ours = (address == 0x29) || (address == 0x44) || (address == 0x48) || (address == 0x77);
        Check(controller.Transfer(address, {}, none) == ours, "Only the simulated addresses answer", address);
    }

    //
    //  The clock must never be held for another device, here the station's M5PM1.
    //
    controller.Start();
    controller.SendByte(0x6E << 1);
    Check(!controller.WantsHold(), "No clock stretching for other devices");
    controller.SendByte(0x77);
    Check(!controller.WantsHold(), "No clock stretching during another device's data");
    controller.Stop();

    bus.SetPower(false);
    Check(!controller.Transfer(0x77, {0xD0}, id), "Nothing answers with the supply off");
    bus.SetPower(true);
    Check(controller.Transfer(0x77, {0xD0}, id), "The sensors answer again with the supply on");

    //
    //  A transfer abandoned part way through must not upset the next one.
    //
    controller.Start();
    controller.SendByte(0x77 << 1);
    Check(controller.Transfer(0x77, {0xD0}, id) && (id[0] == 0x60), "A repeated START recovers the bus");
}

static void TestLink()
{
    Simulator::SensorBus bus;
    Load(bus, {});
    Simulator::LinkProtocol link(bus);
    const auto send = [&link](std::vector<uint8_t> body, uint8_t corrupt) {
        std::vector<uint8_t> frame = {0xA5, static_cast<uint8_t>(body.size())};
        frame.insert(frame.end(), body.begin(), body.end());
        frame.push_back(static_cast<uint8_t>(Simulator::Sht31Model::Crc8(body) ^ corrupt));
        bool complete = false;
        for (uint8_t byte: frame)
        {
            complete = link.Receive(byte);
        }
        return complete;
    };

    const std::vector<uint8_t> readId = {0x03, 0x77, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0xD0};
    Check(!send(readId, 0x01), "The link rejects a bad CRC");
    Check(send(readId, 0x00), "The link takes a good frame");
    std::span<const uint8_t> reply = link.Answer();
    Check((reply.size() == 5) && (reply[0] == 0x5A) && (reply[1] == 2) && (reply[2] == 1) && (reply[3] == 0x60), "The link reads the BME280 chip ID");

    std::vector<uint8_t> unpowered = readId;
    unpowered[0] = 0x02;
    Check(send(unpowered, 0x00), "The link takes a frame with the supply off");
    reply = link.Answer();
    Check((reply.size() == 4) && (reply[2] == 0), "The link NACKs with the supply off");
}

int main()
{
    TestReferenceValues();
    TestSht31();
    TestBme280();
    TestTsl2591();
    TestAds1115();
    TestBus();
    TestLink();
    std::printf("%d checks, %d failed\n", Checks, Failures);
    return (Failures == 0) ? 0 : 1;
}
