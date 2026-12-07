#include "performance_metrics.hpp"

#ifdef Q_OS_WIN
#include <QElapsedTimer>
#include <QHash>
#include <QRegularExpression>
#include <QString>
#include <cmath>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <pdh.h>
#include <pdhmsg.h>

namespace {
quint64 ticks(const FILETIME &value) {
    return (quint64(value.dwHighDateTime) << 32) | value.dwLowDateTime;
}

class Counter {
public:
    explicit Counter(const wchar_t *path) {
        if (PdhOpenQueryW(nullptr, 0, &query) == ERROR_SUCCESS)
            PdhAddEnglishCounterW(query, path, 0, &counter);
    }

    ~Counter() {
        if (query)
            PdhCloseQuery(query);
    }
    Counter(const Counter &) = delete;
    Counter &operator=(const Counter &) = delete;

    template<typename Callback>
    bool sample(Callback report) {
        if (!counter || PdhCollectQueryData(query) != ERROR_SUCCESS)
            return false;
        DWORD bytes = 0;
        DWORD count = 0;
        if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                &bytes, &count, nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA) || !bytes)
            return false;
        auto buffer = std::make_unique<BYTE[]>(bytes);
        auto *items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W *>(buffer.get());
        if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                &bytes, &count, items) != ERROR_SUCCESS)
            return false;
        for (DWORD i = 0; i < count; ++i) {
            const auto &value = items[i].FmtValue;
            if ((value.CStatus == PDH_CSTATUS_VALID_DATA || value.CStatus == PDH_CSTATUS_NEW_DATA)
                    && std::isfinite(value.doubleValue))
                report(QString::fromWCharArray(items[i].szName), value.doubleValue);
        }
        return true;
    }

private:
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER counter = nullptr;
};

struct NetCounters {
    quint64 incoming;
    quint64 outgoing;
};
} // namespace

struct PerformanceMetrics::State {
    quint64 idle = 0;
    quint64 cpuTime = 0;
    std::unique_ptr<Counter> gpu;
    std::unique_ptr<Counter> thermal;
    std::unique_ptr<Counter> thermalFallback;
    QElapsedTimer thermalTime;
    std::optional<PerformanceTemperature> cachedTemperature;
    QElapsedTimer networkTime;
    QHash<quint64, NetCounters> previousNetwork;
};
#else
struct PerformanceMetrics::State {};
#endif

PerformanceMetrics::PerformanceMetrics() : state(std::make_unique<State>()) {}
PerformanceMetrics::~PerformanceMetrics() = default;

std::optional<int> PerformanceMetrics::cpuLoad() {
#ifdef Q_OS_WIN
    FILETIME idle{}, kernel{}, user{};
    if (GetSystemTimes(&idle, &kernel, &user)) {
        const quint64 idleTime = ticks(idle);
        const quint64 totalTime = ticks(kernel) + ticks(user);
        const quint64 previousTotal = state->cpuTime;
        const quint64 previousIdle = state->idle;
        state->cpuTime = totalTime;
        state->idle = idleTime;
        if (previousTotal && totalTime > previousTotal && idleTime >= previousIdle) {
            const auto totalDelta = totalTime - previousTotal;
            const auto idleDelta = qMin(totalDelta, idleTime - previousIdle);
            return qRound(100.0 * (totalDelta - idleDelta) / totalDelta);
        }
    }
#endif
    return {};
}

std::optional<int> PerformanceMetrics::gpuLoad() {
#ifdef Q_OS_WIN
    if (!state->gpu)
        state->gpu = std::make_unique<Counter>(LR"(\GPU Engine(*)\Utilization Percentage)");
    QHash<QString, double> engines;
    const bool sampled = state->gpu->sample([&](const QString &instance, double value) {
        // Each process contributes to the same hardware engine identified after its PID.
        const qsizetype engineStart = instance.indexOf("_luid_", 0, Qt::CaseInsensitive);
        if (engineStart >= 0)
            engines[instance.mid(engineStart).toLower()] += qMax(0.0, value);
    });
    if (!sampled || engines.isEmpty())
        return {};
    double busiest = 0;
    for (double load : engines)
        busiest = qMax(busiest, load);
    return qRound(qMin(100.0, busiest));
#else
    return {};
#endif
}

std::optional<PerformanceTemperature> PerformanceMetrics::temperature() {
#ifdef Q_OS_WIN
    if (state->thermalTime.isValid() && state->thermalTime.elapsed() < 10000)
        return state->cachedTemperature;
    state->thermalTime.start();
    if (!state->thermal)
        state->thermal = std::make_unique<Counter>(LR"(\Thermal Zone Information(*)\High Precision Temperature)");

    const auto collect = [](std::optional<PerformanceTemperature> &result, const QString &zone, double celsius) {
        if (celsius < -40 || celsius > 150)
            return;
        static const QRegularExpression cpuZone(R"((?:^|[.\\_])_?CPU[A-Z0-9]*$)",
                                                 QRegularExpression::CaseInsensitiveOption);
        const bool cpu = cpuZone.match(zone).hasMatch();
        if (!result || (cpu && !result->cpuZone) || (cpu == result->cpuZone && celsius > result->celsius))
            result = PerformanceTemperature{celsius, cpu};
    };
    std::optional<PerformanceTemperature> reading;
    state->thermal->sample([&](const QString &zone, double value) { collect(reading, zone, value / 10 - 273.15); });
    if (!reading || !reading->cpuZone) {
        if (!state->thermalFallback)
            state->thermalFallback = std::make_unique<Counter>(LR"(\Thermal Zone Information(*)\Temperature)");
        std::optional<PerformanceTemperature> fallback;
        state->thermalFallback->sample([&](const QString &zone, double value) { collect(fallback, zone, value - 273.15); });
        if (fallback && (!reading || fallback->cpuZone))
            reading = fallback;
    }
    state->cachedTemperature = reading;
    return reading;
#else
    return {};
#endif
}

std::optional<PerformanceMemory> PerformanceMetrics::memory() {
#ifdef Q_OS_WIN
    MEMORYSTATUSEX stats{};
    stats.dwLength = sizeof(stats);
    if (GlobalMemoryStatusEx(&stats) && stats.ullTotalPhys && stats.ullTotalPhys >= stats.ullAvailPhys)
        return PerformanceMemory{stats.ullTotalPhys - stats.ullAvailPhys, stats.ullTotalPhys};
#endif
    return {};
}

PerformanceNetwork PerformanceMetrics::network(bool wifi) {
    using NetworkState = PerformanceNetwork::State;
#ifdef Q_OS_WIN
    PMIB_IF_TABLE2 table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR) {
        state->previousNetwork.clear();
        state->networkTime.invalidate();
        return {NetworkState::Unavailable};
    }
    const double seconds = state->networkTime.isValid() ? state->networkTime.nsecsElapsed() / 1e9 : 0;
    state->networkTime.start();
    QHash<quint64, NetCounters> current;
    PerformanceNetwork result{NetworkState::Disconnected};
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const auto &adapter = table->Table[i];
        const bool wireless = adapter.Type == IF_TYPE_IEEE80211 ||
            adapter.PhysicalMediumType == NdisPhysicalMediumNative802_11 ||
            adapter.PhysicalMediumType == NdisPhysicalMediumWirelessLan;
        if (!adapter.InterfaceAndOperStatusFlags.HardwareInterface || adapter.OperStatus != IfOperStatusUp ||
                (wifi ? !wireless : wireless || adapter.Type != IF_TYPE_ETHERNET_CSMACD))
            continue;

        const auto id = adapter.InterfaceLuid.Value;
        current.insert(id, {adapter.InOctets, adapter.OutOctets});
        const auto previous = state->previousNetwork.constFind(id);
        if (seconds > 0 && previous != state->previousNetwork.cend() &&
                adapter.InOctets >= previous->incoming && adapter.OutOctets >= previous->outgoing) {
            result.state = NetworkState::Connected;
            result.incoming += (adapter.InOctets - previous->incoming) / seconds;
            result.outgoing += (adapter.OutOctets - previous->outgoing) / seconds;
        }
    }
    FreeMibTable(table);
    if (result.state == NetworkState::Disconnected && !current.isEmpty())
        result.state = NetworkState::Measuring;
    state->previousNetwork = std::move(current);
    return result;
#else
    Q_UNUSED(wifi);
    return {NetworkState::Unavailable};
#endif
}
