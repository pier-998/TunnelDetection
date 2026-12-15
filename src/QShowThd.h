#pragma once

#include <QObject>
#include "Globals.h"
#include "Camera.h"
#include "AutoExposureController.h"
#include <algorithm>
#include <cmath>

// 隧道自动曝光阶段上下文：仅描述当前是否允许自动调节，不保存独立曝光记忆。
enum class TunnelExposurePhase { Hold, Adjust, Learn, Continuous };

struct TunnelExposureContext
{
    TunnelExposurePhase phase = TunnelExposurePhase::Hold;
    unsigned cameraMask = 0;
    unsigned session = 0;
    bool sessionActive = false; // true 代表采集会话仍在进行，避免停止采集被误判为出隧道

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

class QShowThd : public QObject
{
	Q_OBJECT

public:
	QShowThd(QObject *parent);
	~QShowThd();

	void setCamera(ICamera *pDel[], CAMERAINFORSTRUCT camInfor[]);
	void setCamera(QLabel* plabel[]);

    void reloadCameraLimits() { m_limitsChanged.store(true); }
	void startThd();
	void stopThd();
	void readThd(__int64 readPos = 0, __int64 readH = 0);
	void pauseThd();
	void setAutoExposureContext(const TunnelExposureContext& context);
	long long currentTime_S;
	long long currentTime_E;

public:
	std::thread genOrgThreads;
	static void genOrgJpgFun(QShowThd* pParameter);
	void sub_genOrgJpgFun();
	std::mutex my_lock_org;
	std::atomic<bool> m_isBreakThd_org{false};
	std::atomic<bool> m_isCanRun_org{false};

	void Capture(BYTE* pBits, int w, int h, QString imgName);

	AutoExposureController m_aec[MAXCAMNUM]; // 每台相机一个控制器(状态独立)
	double m_currentExposure[MAXCAMNUM];
	double m_currentGain[MAXCAMNUM];
	double m_autoMin[MAXCAMNUM];
	double m_autoMax[MAXCAMNUM];
	int m_aeCounter[MAXCAMNUM];
	int m_aeInterval[MAXCAMNUM];
	int m_aeFailureCount[MAXCAMNUM];
	int m_aeHoldLogCounter[MAXCAMNUM];
	bool m_autoReady[MAXCAMNUM];
	bool m_autoOverrideActive[MAXCAMNUM];
	bool m_prevAutoEnabled = false;  // 上一周期总开关状态(用于上升沿播种)
	int m_aeWarmupPackets[MAXCAMNUM]{};

	void enterAutoBrightnessMode();
	void leaveAutoBrightnessMode();
	void updateAutoBrightness();
	void syncAutoExposureContext();
	void disableAutoBrightness(int camera, const QString& reason);
	bool saveAutoExposureConfig(unsigned cameraMask);
signals:
	void threadover_Camdat_std(QPixmap picQPixmap,int iChlV);

private:
    std::atomic<bool> m_limitsChanged{false};
    void configureLimits(int i);
	std::mutex m_exposureContextMutex;
	TunnelExposureContext m_requestedExposureContext;
	TunnelExposureContext m_activeExposureContext;
	bool m_exposureContextInitialized = false;
	ICamera *m_cam[MAXCAMNUM];
	CAMERAINFORSTRUCT m_camInfor[MAXCAMNUM];
	unsigned char* pDataBuffer[MAXCAMNUM];
	__int64 pDataBufferSize[MAXCAMNUM];
	QLabel* m_labelShow[MAXCAMNUM];

};


