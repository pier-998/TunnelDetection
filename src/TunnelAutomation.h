#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include "ED1Cover.h"

// 台账的两端均为 km。对外的距离统一为 m，沿行车方向尚未到达为正。
namespace TunnelAutomation {
constexpr double epsilonM = 1e-6;
constexpr double designSpeedKmh = 120.0; // 与 GYK 过滤的速度上限一致
constexpr int relayDelayMs = 1000;        // 动作前后各一次
constexpr double reserveSeconds = 10.0;

struct Route {
    bool increasing;
    int beforeM;
    int afterM;

    int step() const { return increasing ? 1 : -1; }
    template<class Row> double entry(const Row& r) const {
        return increasing ? r.tunnel_startMil : r.tunnel_endMil;
    }
    template<class Row> double exitKm(const Row& r) const {
        return increasing ? r.tunnel_endMil : r.tunnel_startMil;
    }
    template<class Row> double toEntry(const Row& r, double km) const {
        return (entry(r) - km) * step() * 1000.0;
    }
    template<class Row> double toStart(const Row& r, double km) const {
        return toEntry(r, km) - beforeM;
    }
    template<class Row> double toStop(const Row& r, double km) const {
        return (exitKm(r) - km) * step() * 1000.0 + afterM;
    }
    template<class Row> double gap(const Row& prev, const Row& next) const {
        return toEntry(next, exitKm(prev));
    }
    template<class Row> bool merges(const Row& prev, const Row& next) const {
        return gap(prev, next) < double(beforeM) + afterM - epsilonM;
    }
};

struct Timing {
    int strokeSeconds;
    double speedKmh;
    bool viaEd1 = false;
    bool valid() const {
        if (viaEd1) return true;
        return strokeSeconds > 0 && strokeSeconds <= (std::numeric_limits<int>::max)() / 1000;
    }
    // 即使此时停车，也按线路设计速度留足加速余量。
    double oneWayM() const {
        const double speed = (std::max)(designSpeedKmh, std::abs(speedKmh));
        const double actionSeconds = viaEd1 ? double(ED1Cover::budgetSeconds)
                                            : strokeSeconds + 2.0 * relayDelayMs / 1000.0;
        return std::ceil(speed * (actionSeconds + reserveSeconds) / 3.6 - epsilonM);
    }
    bool prepare(double toStartM) const {
        return toStartM <= oneWayM() + epsilonM;
    }
    bool allowClose(double gapM, double toStartM, int thresholdM) const {
        return valid() && thresholdM >= 0 && gapM > thresholdM + epsilonM &&
               toStartM > 2.0 * oneWayM() + epsilonM;
    }
};

// 每个行车方向的每次接近只触发一次，防止每 100 ms 重发指令。
struct Approach {
    int prepared = -1;
    bool take(int index, double toStartM, const Timing& timing) {
        if (index == prepared || !timing.prepare(toStartM)) return false;
        prepared = index;
        return true;
    }
};
}
