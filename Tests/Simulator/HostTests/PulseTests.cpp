//
//  Unit tests of the reed switch timing.
//
#include "ReedSwitch.hpp"
#include "TestSupport.hpp"

#include <cstdint>
#include <vector>

struct Edge
{
    int64_t timeUs;
    bool closed;
};

//
//  Run as the timer interrupt does, from edge to edge, up to the end time.
//
static std::vector<Edge> RunUntil(Simulator::ReedSwitch &contact, int64_t endUs)
{
    std::vector<Edge> edges;
    while (contact.NextUs() <= endUs)
    {
        const int64_t timeUs = contact.NextUs();
        edges.push_back({.timeUs = timeUs, .closed = contact.Advance(timeUs)});
    }
    return edges;
}

static void TestSteadyRate()
{
    Simulator::ReedSwitch contact;
    contact.SetFrequency(25000, 0);
    const std::vector<Edge> edges = RunUntil(contact, 10000000);
    Near(contact.Pulses(), 250, 0, "25 Hz for 10 s");
    Near(static_cast<double>(edges[2].timeUs - edges[0].timeUs), 40000, 0, "25 Hz period");
    Near(static_cast<double>(edges[1].timeUs - edges[0].timeUs), 20000, 0, "closed for half the period");
    bool alternate = true;
    for (size_t index = 0; index < edges.size(); index++)
    {
        alternate = alternate && (edges[index].closed == ((index % 2) == 0));
    }
    Check(alternate, "edges alternate");
}

//
//  Changing the rate every second must not lose or add pulses, including through calms and at
//  rates below one pulse a second.
//
static void TestChangingRate()
{
    Simulator::ReedSwitch contact;
    double wanted = 0.0;
    int64_t timeUs = 0;
    for (uint32_t second = 0; second < 3600; second++)
    {
        const uint32_t milliHertz = ((second % 60) < 10) ? 0 : ((second * 7919) % 50000) / (((second / 60) % 2 == 0) ? 1 : 100);
        contact.SetFrequency(milliHertz, timeUs);
        wanted += milliHertz / 1000.0;
        timeUs += 1000000;
        RunUntil(contact, timeUs - 1);
        Near(contact.Pulses(), wanted, 1.5, "pulses follow a changing rate");
    }
}

static void TestTips()
{
    Simulator::ReedSwitch contact;
    contact.AddPulses(3, 200000, 1000);
    std::vector<Edge> edges = RunUntil(contact, 5000000);
    Check(edges.size() == 6, "three tips", static_cast<double>(edges.size()), 6);
    Near(static_cast<double>(edges[0].timeUs), 1000, 0, "the first tip is at once");
    Near(static_cast<double>(edges[4].timeUs), 401000, 0, "the third tip is two intervals later");
    Check(contact.NextUs() == Simulator::ReedSwitch::NEVER, "no more tips");

    contact.AddPulses(1, 200000, 5000000);
    contact.AddPulses(1, 200000, 5000100);
    edges = RunUntil(contact, 6000000);
    //
    //  The second call has already carried out the first tip's closing edge.
    //
    Check(edges.size() == 3, "two more tips", static_cast<double>(edges.size()), 3);
    Near(static_cast<double>(edges[1].timeUs), 5200000, 0, "a tip too soon waits");
    Near(contact.Pulses(), 5, 0, "tip count");
}

static void TestBounce()
{
    Simulator::ReedSwitch contact;
    contact.SetBounce(4, 500);
    contact.AddPulses(1, 200000, 0);
    std::vector<Edge> edges = RunUntil(contact, 1000000);
    Check(edges.size() == 10, "four bounces add eight edges", static_cast<double>(edges.size()), 10);
    Near(contact.Pulses(), 1, 0, "bounces are not pulses");
    Check(!edges.back().closed, "the contact ends open");

    contact.SetBounce(50, 10000);
    contact.AddPulses(1, 200000, 1000000);
    edges = RunUntil(contact, 2000000);
    Check((edges.size() % 2 == 0) && (edges.back().timeUs == 1050000), "too many bounces are cut to fit");
}

static void TestStop()
{
    Simulator::ReedSwitch contact;
    contact.SetFrequency(1000, 0);
    Check(contact.Advance(1000000), "closed at the first pulse");
    contact.Stop();
    Check(!contact.Advance(1000001), "stopping opens the contact");
    Check(contact.NextUs() == Simulator::ReedSwitch::NEVER, "stopping ends the pulses");
}

int main()
{
    TestSteadyRate();
    TestChangingRate();
    TestTips();
    TestBounce();
    TestStop();
    return TestResult();
}
