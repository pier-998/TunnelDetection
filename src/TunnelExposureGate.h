#pragma once

#include <algorithm>
#include <cmath>
#include <chrono>

// 录制会话可以跨洞。调光窗口只包含一座隧道，使用该行的真实里程和本机相机。
struct TunnelExposureWindow
{
    int row;
    double startKm;
    double endKm;
    unsigned cameraMask;
    bool finished = false;

    bool advance(double km, bool increasing, int enterM, int exitM,
                 bool merged, double extraTravelM = 0.0)
    {
        if (finished || !std::isfinite(km) || !std::isfinite(startKm) || !std::isfinite(endKm) ||
            !std::isfinite(extraTravelM) || row < 0 || !cameraMask)
            return false;
        const double low = (std::min)(startKm, endKm);
        const double high = (std::max)(startKm, endKm);
        const double travelled = (increasing ? km - low : high - km) * 1000.0;
        const double remaining = (increasing ? high - km : km - low) * 1000.0;
        constexpr double epsM = 1e-6;
        // 进洞达到门限才开放，到出洞门限立即冻结。有效长度为零或负数的短洞全程保持。
        if (travelled + epsM < (std::max)(0, enterM)) return false;
        if (remaining > (std::max)(0, exitM) + (std::max)(0.0, extraTravelM) + epsM)
            return true;
        // 同一连录组内，里程修正小幅回退时也不能重新开启已经结束的洞。
        // 新建录制组时重建所有窗口，反向重跑不受上一次行程影响。
        finished = merged;
        return false;
    }
};

// GYK 两次报数之间，若脉冲修正已经追上估算行程，不再重复补距。
// 估算只允许提前冻结旧洞，不能用于开启下一洞，也不修改录制里程。
inline double exposureExitGuardM(double km, double lastGykKm, bool increasing,
                                 double speedKmh, double elapsedMs)
{
    const double correctedM = (km - lastGykKm) * (increasing ? 1000.0 : -1000.0);
    const double expectedM = std::abs(speedKmh) * (std::max)(0.0, elapsedMs) / 3600.0;
    return (std::max)(0.0, expectedM - (std::max)(0.0, correctedM));
}

enum class TunnelExposurePhase { Hold, Adjust, Learn, Continuous };

struct TunnelExposureContext
{
    static constexpr std::chrono::milliseconds refreshLimit{500};
    TunnelExposurePhase phase = TunnelExposurePhase::Hold;
    unsigned cameraMask = 0;
    unsigned session = 0;       // 录制会话号保持不变
    bool sessionActive = false;
    int tunnelRow = -1;         // 仅在自动调光窗口内有效
    unsigned long long revision = 0; // 版本由显示线程的发布入口统一分配

    bool adjusts(int camera) const
    {
        return phase == TunnelExposurePhase::Continuous ||
            (phase != TunnelExposurePhase::Hold && camera >= 0 && camera < 32 &&
             (cameraMask & (1u << camera)) != 0);
    }

    bool sameGate(const TunnelExposureContext& other) const
    {
        return phase == other.phase && cameraMask == other.cameraMask &&
               session == other.session && sessionActive == other.sessionActive &&
               tunnelRow == other.tunnelRow;
    }

    bool exitsTo(const TunnelExposureContext& next) const
    {
        return sessionActive && next.sessionActive && session == next.session &&
               tunnelRow >= 0 && tunnelRow != next.tunnelRow &&
               (phase == TunnelExposurePhase::Learn || phase == TunnelExposurePhase::Adjust);
    }
};
