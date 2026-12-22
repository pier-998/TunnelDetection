#pragma once

#include <QObject>
#include "Globals.h"
#include "Camera.h"
#include "AutoExposureController.h"
#include <algorithm>
#include <cmath>

#include "TunnelExposureGate.h"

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
    bool exposurePacketCurrent() const;
    std::chrono::steady_clock::time_point m_exposureRefresh{};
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


