#pragma once

#include <algorithm>
#include <cmath>

// 存储的提前/延后范围不等于物理洞内范围。该状态由主界面发布，显示线程消费。
enum class TunnelExposurePhase { Hold, Adjust, Learn, Continuous };

struct TunnelExposureContext
{
    TunnelExposurePhase phase = TunnelExposurePhase::Hold;
    unsigned cameraMask = 0;
    unsigned session = 0;

    bool adjusts(int camera) const
    {
        return phase == TunnelExposurePhase::Continuous ||
            (phase != TunnelExposurePhase::Hold && camera >= 0 && camera < 32 &&
             (cameraMask & (1u << camera)) != 0);
    }
};

inline TunnelExposurePhase tunnelExposurePhase(double mileageKm, double endpoint1Km,
    double endpoint2Km, bool increasing, double portalMarginMeters = 5.0)
{
    if (!std::isfinite(mileageKm) || !std::isfinite(endpoint1Km) ||
        !std::isfinite(endpoint2Km) || endpoint1Km == endpoint2Km)
        return TunnelExposurePhase::Hold;
    const double low = std::min(endpoint1Km, endpoint2Km);
    const double high = std::max(endpoint1Km, endpoint2Km);
    if (mileageKm < low || mileageKm > high)
        return TunnelExposurePhase::Hold;
    const double travelled = (increasing ? mileageKm - low : high - mileageKm) * 1000.0;
    const double remaining = (increasing ? high - mileageKm : mileageKm - low) * 1000.0;
    return travelled > portalMarginMeters && remaining > portalMarginMeters
        ? TunnelExposurePhase::Learn : TunnelExposurePhase::Adjust;
}

// 仅记忆成功回读的洞内稳定参数；出洞/短隧道/失败只能清空候选，不能覆盖记忆。
// 不写 Config.xml，生命周期为本次运行，同一相机重连和亮度模式切换可继续使用。
class TunnelExposureMemory
{
public:
    bool hasValue() const { return m_valid; }
    double exposure(double fallback) const { return m_valid ? m_exposure : fallback; }
    double gain(double fallback) const { return m_valid ? m_gain : fallback; }
    void resetCandidate() { m_stableCount = 0; }

    bool observe(bool eligible, double exposure, double gain)
    {
        if (!eligible || !std::isfinite(exposure) || exposure <= 0.0 || !std::isfinite(gain))
        {
            resetCandidate();
            return false;
        }
        if (m_stableCount == 0 ||
            std::abs(exposure - m_candidateExposure) > std::max(0.0001, m_candidateExposure * 0.01) ||
            std::abs(gain - m_candidateGain) > 0.05)
        {
            m_stableCount = 1;
            m_candidateExposure = exposure;
            m_candidateGain = gain;
            return false;
        }
        m_stableCount = std::min(m_stableCount + 1, 3);
        if (m_stableCount < 3)
            return false;
        const bool changed = !m_valid || std::abs(m_exposure - exposure) > 0.0001 ||
            std::abs(m_gain - gain) > 0.0001;
        m_exposure = exposure;
        m_gain = gain;
        m_valid = true;
        return changed;
    }

private:
    bool m_valid = false;
    double m_exposure = 0.0;
    double m_gain = 0.0;
    double m_candidateExposure = 0.0;
    double m_candidateGain = 0.0;
    int m_stableCount = 0;
};
