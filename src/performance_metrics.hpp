#pragma once

#include <QtTypes>
#include <memory>
#include <optional>

struct PerformanceMemory {
    quint64 used;
    quint64 total;
};

struct PerformanceTemperature {
    double celsius;
    bool cpuZone;
};

struct PerformanceNetwork {
    enum class State { Unavailable, Disconnected, Measuring, Connected };
    State state;
    double incoming = 0;
    double outgoing = 0;
};

class PerformanceMetrics {
public:
    PerformanceMetrics();
    ~PerformanceMetrics();

    std::optional<int> cpuLoad();
    std::optional<int> gpuLoad();
    std::optional<PerformanceTemperature> temperature();
    std::optional<PerformanceMemory> memory();
    PerformanceNetwork network(bool wifi);

private:
    struct State;
    const std::unique_ptr<State> state;
};
