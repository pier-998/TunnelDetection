//#include "stdafx.h"
#include "QShowThd.h"

QShowThd::QShowThd(QObject *parent)
	: QObject(parent)
{
	for (int i = 0; i < MAXCAMNUM; ++i)
	{
		m_cam[i] = nullptr;
		pDataBuffer[i] = nullptr;
		pDataBufferSize[i] = 0;
		m_currentExposure[i] = 0.0;
		m_currentGain[i] = 0.0;
		m_manualExposureBeforeAuto[i] = 0.0;
		m_manualGainBeforeAuto[i] = 0.0;
		m_autoMin[i] = 75.0;
		m_autoMax[i] = 175.0;
		m_aeCounter[i] = 0;
		m_aeInterval[i] = 1;
		m_aeFailureCount[i] = 0;
		m_aeHoldLogCounter[i] = 0;
		m_autoReady[i] = false;
		m_autoOverrideActive[i] = false;
		m_manualStateSaved[i] = false;
	}
}

QShowThd::~QShowThd()
{
	stopThd();
	for (int i = 0; i < MAXCAMNUM; ++i)
		delete[] pDataBuffer[i];
}
void QShowThd::setCamera(ICamera *pDel[], CAMERAINFORSTRUCT camInfor[])
{
	for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
	{
		m_cam[i] = pDel[i];
		if (m_camInfor[i].Name != camInfor[i].Name ||
			m_camInfor[i].ImageWidth != camInfor[i].ImageWidth ||
			m_camInfor[i].PictureHeight != camInfor[i].PictureHeight)
			m_tunnelExposure[i] = TunnelExposureMemory{};
		m_camInfor[i] = camInfor[i];
		m_autoMin[i] = std::clamp(m_camInfor[i].AutoBrightnessMin, 1.0, 253.0);
		m_autoMax[i] = std::clamp(m_camInfor[i].AutoBrightnessMax,
			m_autoMin[i] + 1.0, 254.0);
		m_aeInterval[i] = std::clamp(m_camInfor[i].AutoBrightnessInterval, 1, 30);
		m_aec[i].configure(m_autoMin[i], m_autoMax[i],
			m_camInfor[i].AutoBrightnessMaxStepRatio,
			m_camInfor[i].AutoBrightnessTrimPercent);

		delete[] pDataBuffer[i];
		pDataBufferSize[i] = MAXFRAME*m_camInfor[i].iSizeFrame;
		pDataBuffer[i] = new BYTE[pDataBufferSize[i]];
		memset((void *)pDataBuffer[i], 0, pDataBufferSize[i]);
	}

}
void QShowThd::setCamera(QLabel* plabel[])
{
	for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
	{
		m_labelShow[i] = plabel[i];
	}
}
void QShowThd::startThd()
{
	if (genOrgThreads.joinable()) return;
	m_isBreakThd_org = true;
	m_isCanRun_org = true;
	genOrgThreads = std::thread(genOrgJpgFun, this);
}
void QShowThd::stopThd()
{
	m_isBreakThd_org = false;
	m_isCanRun_org = false;
	if (genOrgThreads.joinable()) genOrgThreads.join();
}
void QShowThd::readThd(__int64 readPos, __int64 readH)
{
	currentTime_S = QDateTime::currentDateTime().toMSecsSinceEpoch();
	m_isCanRun_org = true;
}
void QShowThd::pauseThd()
{
	m_isCanRun_org = false;
}
void QShowThd::setAutoExposureContext(const TunnelExposureContext& context)
{
	std::lock_guard<std::mutex> lock(m_exposureContextMutex);
	m_requestedExposureContext = context;
}
void QShowThd::genOrgJpgFun(QShowThd* pParameter)
{
	pParameter->sub_genOrgJpgFun();
}
void QShowThd::sub_genOrgJpgFun()
{
	while (m_isBreakThd_org)
	{
		std::lock_guard<std::mutex> lockGuard(my_lock_org);
		std::this_thread::sleep_for(std::chrono::milliseconds(g_program_setInfor.ShowThdTime));

		// 模式边沿不依赖图像队列。即使相机暂时没有新帧，取消自动后也会立即
		// 恢复进入自动前的手动曝光/增益以及相机内部AE/AG状态。
		const bool autoEnabled = g_autoBrightnessEnabled.load();
		if (autoEnabled && !m_prevAutoEnabled)
			enterAutoBrightnessMode();
		else if (!autoEnabled && m_prevAutoEnabled)
			leaveAutoBrightnessMode();
		if (autoEnabled)
			syncAutoExposureContext();

		if (m_isCanRun_org)
		{
			// 1.判断4个采集队列的数据都超过“4096图片”，则开始刷新显示
			int isum = 0;
			for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
			{
				if (m_cam[i]->IsShowII())
				{
					isum += 1;
 				}
 			}
			if (isum < g_program_setInfor.CameraNumber)
			{
				continue;
			}

			// 2.顺序读取4个队列，放到4个缓存区域
			for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
			{
				m_cam[i]->GetShowDeqDataII(pDataBuffer[i], MAXFRAME);
			}

			// 2.5 自动亮度——严格由总开关门控。手动模式不测亮度、不下发参数。
			if (autoEnabled)
				updateAutoBrightness();

			// 3.对应在4个窗口显示
			for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
			{
// 				QString imgName = QString("cam-%2.jpg").arg(i + 1, 2, 10, QChar('0'));
// 				Capture(pDataBuffer[i], m_camInfor[i].ImageWidth, m_camInfor[i].PictureHeight, imgName);
 
				//刷新显示
				//图像宽高通过参数文件设置
				if (m_camInfor[i].isColorCamera == 0)//黑白
				{
					QImage picQImage = QImage(pDataBuffer[i], m_camInfor[i].ImageWidth, m_camInfor[i].PictureHeight, QImage::Format_Indexed8);
					QPixmap picQPixmap = QPixmap::fromImage(picQImage);
					emit threadover_Camdat_std(picQPixmap, i);
				}
				else if (m_camInfor[i].isColorCamera == 1) // 彩色
				{
					QImage picQImage = QImage(pDataBuffer[i], m_camInfor[i].ImageWidth, m_camInfor[i].PictureHeight, QImage::Format_RGB888);
					QPixmap picQPixmap = QPixmap::fromImage(picQImage);
					emit threadover_Camdat_std(picQPixmap, i);
				}

			


			}

			
		
			
			currentTime_E = QDateTime::currentDateTime().toMSecsSinceEpoch();
			long long abc1 = abs(currentTime_E - currentTime_S);

		}
	}
	if (m_prevAutoEnabled)
		leaveAutoBrightnessMode();
}

void QShowThd::enterAutoBrightnessMode()
{
	m_prevAutoEnabled = true;
	m_exposureContextInitialized = false;
	for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
	{
		m_autoReady[i] = false;
		m_autoOverrideActive[i] = false;
		m_manualStateSaved[i] = false;
		m_aeCounter[i] = 0;
		m_aeFailureCount[i] = 0;
		m_aeHoldLogCounter[i] = 0;
		m_aec[i].reset();
		m_tunnelExposure[i].resetCandidate();
		if (m_cam[i] == nullptr)
			continue;

		m_autoOverrideActive[i] = m_cam[i]->BeginSoftwareAutoBrightness();
		if (!m_autoOverrideActive[i])
		{
			qWarning() << m_camInfor[i].Name
				<< QStringLiteral("自动亮度启动失败：无法关闭相机内部自动曝光/增益");
			continue;
		}
		double exposure = 0.0;
		double gain = 0.0;
		const bool exposureOk = m_cam[i]->GetExpTime(exposure);
		const bool gainOk = m_cam[i]->GetCamGain(gain);
		if (!exposureOk || !gainOk || exposure <= 0.0 ||
			!std::isfinite(exposure) || !std::isfinite(gain))
		{
			qWarning() << m_camInfor[i].Name
				<< QStringLiteral("自动亮度启动失败：无法读取有效曝光/增益");
			m_cam[i]->EndSoftwareAutoBrightness();
			m_autoOverrideActive[i] = false;
			continue;
		}

		m_currentExposure[i] = exposure;
		m_currentGain[i] = gain;
		m_manualExposureBeforeAuto[i] = exposure;
		m_manualGainBeforeAuto[i] = gain;
		m_manualStateSaved[i] = true;
		m_autoReady[i] = true;
		qInfo() << m_camInfor[i].Name << QStringLiteral("自动亮度已启动")
			<< QStringLiteral("允许范围") << m_autoMin[i] << "~" << m_autoMax[i]
			<< QStringLiteral("曝光") << exposure
			<< QStringLiteral("增益") << gain;
	}
}

void QShowThd::leaveAutoBrightnessMode()
{
	for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
	{
		if (m_cam[i] == nullptr)
			continue;

		// 先恢复进入自动前的手动值，再恢复相机内部AE/AG模式，保证切回手动后
		// 与开启自动之前一致。失败仅记录，不修改Config中的手动参数。
		if (m_manualStateSaved[i])
		{
			const bool exposureOk = m_cam[i]->SetExpTime(m_manualExposureBeforeAuto[i]);
			const bool gainOk = m_cam[i]->SetCamGain(m_manualGainBeforeAuto[i]);
			if (!exposureOk || !gainOk)
				qWarning() << m_camInfor[i].Name << QStringLiteral("退出自动亮度时恢复手动参数失败");
		}
		if (m_autoOverrideActive[i])
			m_cam[i]->EndSoftwareAutoBrightness();

		m_autoReady[i] = false;
		m_autoOverrideActive[i] = false;
		m_manualStateSaved[i] = false;
		m_aec[i].reset();
		m_tunnelExposure[i].resetCandidate();
	}
	m_prevAutoEnabled = false;
	qInfo() << QStringLiteral("自动亮度已关闭，已恢复进入自动前的手动参数");
}

void QShowThd::disableAutoBrightness(int i, const QString& reason)
{
	m_autoReady[i] = false;
	m_tunnelExposure[i].resetCandidate();
	if (m_manualStateSaved[i])
	{
		const bool exposureOk = m_cam[i]->SetExpTime(m_manualExposureBeforeAuto[i]);
		const bool gainOk = m_cam[i]->SetCamGain(m_manualGainBeforeAuto[i]);
		if (!exposureOk || !gainOk)
			qWarning() << m_camInfor[i].Name << QStringLiteral("停用自动亮度时恢复手动参数失败");
		m_manualStateSaved[i] = false;
	}
	if (m_autoOverrideActive[i])
	{
		m_cam[i]->EndSoftwareAutoBrightness();
		m_autoOverrideActive[i] = false;
	}
	qCritical() << m_camInfor[i].Name << QStringLiteral("自动亮度已停用：") << reason;
}

bool QShowThd::applyTunnelExposure(int i)
{
	const auto& info = m_camInfor[i];
	if (info.ExposureTimeMin <= 0 || info.ExposureTimeMax < info.ExposureTimeMin ||
		info.GainMax < info.GainMin)
		return false;
	const double exposure = std::clamp(m_tunnelExposure[i].exposure(m_manualExposureBeforeAuto[i]),
		static_cast<double>(info.ExposureTimeMin), static_cast<double>(info.ExposureTimeMax));
	const double gain = std::clamp(m_tunnelExposure[i].gain(m_manualGainBeforeAuto[i]),
		static_cast<double>(info.GainMin), static_cast<double>(info.GainMax));
	// 降增益优先，避免从较亮的出口状态切回时产生额外过曝。
	bool setOk = true;
	if (gain < m_currentGain[i])
	{
		setOk = m_cam[i]->SetCamGain(gain);
		setOk = m_cam[i]->SetExpTime(exposure) && setOk;
	}
	else
	{
		setOk = m_cam[i]->SetExpTime(exposure);
		setOk = m_cam[i]->SetCamGain(gain) && setOk;
	}
	double actualExposure = 0.0, actualGain = 0.0;
	const bool exposureRead = m_cam[i]->GetExpTime(actualExposure);
	const bool gainRead = m_cam[i]->GetCamGain(actualGain);
	if (!setOk || !exposureRead || !gainRead || !std::isfinite(actualExposure) ||
		!std::isfinite(actualGain) || actualExposure < info.ExposureTimeMin ||
		actualExposure > info.ExposureTimeMax || actualGain < info.GainMin || actualGain > info.GainMax ||
		std::abs(actualExposure - exposure) > std::max(0.0001, exposure * 0.01) ||
		std::abs(actualGain - gain) > 0.05)
		return false;
	m_currentExposure[i] = actualExposure;
	m_currentGain[i] = actualGain;
	qInfo() << info.Name << (m_tunnelExposure[i].hasValue()
		? QStringLiteral("应用洞内记忆参数") : QStringLiteral("应用首次洞内基准参数"))
		<< QStringLiteral("曝光") << actualExposure << QStringLiteral("增益") << actualGain;
	return true;
}

void QShowThd::syncAutoExposureContext()
{
	TunnelExposureContext context;
	{
		std::lock_guard<std::mutex> lock(m_exposureContextMutex);
		context = m_requestedExposureContext;
	}
	if (m_exposureContextInitialized && context.phase == m_activeExposureContext.phase &&
		context.cameraMask == m_activeExposureContext.cameraMask &&
		context.session == m_activeExposureContext.session)
		return;
	for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
	{
		m_tunnelExposure[i].resetCandidate();
		if (!m_autoReady[i]) continue;
		const bool adjusts = context.adjusts(i);
		const bool wasAdjusting = m_exposureContextInitialized && m_activeExposureContext.adjusts(i);
		const bool newSession = !m_exposureContextInitialized ||
			context.session != m_activeExposureContext.session;
		const bool continuousChanged = (context.phase == TunnelExposurePhase::Continuous) !=
			(m_activeExposureContext.phase == TunnelExposurePhase::Continuous);
		if (newSession || adjusts != wasAdjusting || continuousChanged)
		{
			m_aec[i].reset();
			m_aeCounter[i] = 0;
			m_aeWarmupPackets[i] = adjusts && context.phase != TunnelExposurePhase::Continuous ? 2 : 0;
			if (context.phase != TunnelExposurePhase::Continuous && !applyTunnelExposure(i))
			{
				disableAutoBrightness(i, QStringLiteral("洞内预置曝光/增益下发或回读失败，请检查参数上下限"));
				continue;
			}
		}
	}
	m_activeExposureContext = context;
	m_exposureContextInitialized = true;
	const char* phaseName = context.phase == TunnelExposurePhase::Hold ? "洞外保持" :
		context.phase == TunnelExposurePhase::Adjust ? "洞口调节（不更新记忆）" :
		context.phase == TunnelExposurePhase::Learn ? "洞内调节并学习" : "连续自动亮度";
	qInfo() << QStringLiteral("自动亮度阶段") << QString::fromUtf8(phaseName)
		<< QStringLiteral("会话") << context.session << QStringLiteral("通道掩码") << context.cameraMask;
}

void QShowThd::updateAutoBrightness()
{
	for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
	{
		if (!m_autoReady[i] || m_cam[i] == nullptr)
			continue;
		if (!m_activeExposureContext.adjusts(i))
			continue;
		// 显示队列最多两包；入洞/重新预置后先让旧图和跨边界拼图通过显示与存储，
		// 不用它们测光，防止刚入洞又被排队的洞外暗画面推高曝光。
		if (m_aeWarmupPackets[i] > 0)
		{
			--m_aeWarmupPackets[i];
			continue;
		}
		if (++m_aeCounter[i] < m_aeInterval[i])
			continue;
		m_aeCounter[i] = 0;

		const int channels = m_camInfor[i].isColorCamera == 1 ? 3 : 1;
		const AutoExposureAdjustment adjustment = m_aec[i].adjust(
			pDataBuffer[i], m_camInfor[i].PictureHeight, m_camInfor[i].ImageWidth, channels,
			m_currentExposure[i], m_currentGain[i],
			m_camInfor[i].ExposureTimeMin, m_camInfor[i].ExposureTimeMax,
			m_camInfor[i].GainMin, m_camInfor[i].GainMax);
		if (!adjustment.valid)
		{
			m_tunnelExposure[i].resetCandidate();
			qWarning() << m_camInfor[i].Name << QStringLiteral("自动亮度跳过：亮度或参数无效");
			continue;
		}

		bool setOk = true;
		if (adjustment.changed)
		{
			const bool exposureChanged = std::abs(adjustment.exposure - m_currentExposure[i]) > 0.0001;
			const bool gainChanged = std::abs(adjustment.gain - m_currentGain[i]) > 0.0001;
			// 变暗时先降增益；增亮时先加曝光。两种情况下都减少瞬时过曝风险。
			if (adjustment.gain < m_currentGain[i])
			{
				if (gainChanged) setOk = m_cam[i]->SetCamGain(adjustment.gain) && setOk;
				if (exposureChanged) setOk = m_cam[i]->SetExpTime(adjustment.exposure) && setOk;
			}
			else
			{
				if (exposureChanged) setOk = m_cam[i]->SetExpTime(adjustment.exposure) && setOk;
				if (gainChanged) setOk = m_cam[i]->SetCamGain(adjustment.gain) && setOk;
			}
		}

		double actualExposure = m_currentExposure[i];
		double actualGain = m_currentGain[i];
		const bool readOk = m_cam[i]->GetExpTime(actualExposure) &&
			m_cam[i]->GetCamGain(actualGain) && std::isfinite(actualExposure) &&
			std::isfinite(actualGain) && actualExposure >= m_camInfor[i].ExposureTimeMin &&
			actualExposure <= m_camInfor[i].ExposureTimeMax && actualGain >= m_camInfor[i].GainMin &&
			actualGain <= m_camInfor[i].GainMax;
		const bool stable = m_activeExposureContext.phase == TunnelExposurePhase::Learn &&
			setOk && readOk && !adjustment.changed &&
			adjustment.brightness >= m_autoMin[i] && adjustment.brightness <= m_autoMax[i] &&
			std::abs(actualExposure - m_currentExposure[i]) <= std::max(0.0001, m_currentExposure[i] * 0.01) &&
			std::abs(actualGain - m_currentGain[i]) <= 0.05;
		if (m_tunnelExposure[i].observe(stable, actualExposure, actualGain))
			qInfo() << m_camInfor[i].Name << QStringLiteral("洞内稳定参数已记忆")
				<< QStringLiteral("曝光") << actualExposure << QStringLiteral("增益") << actualGain;
		if (setOk && readOk)
		{
			m_currentExposure[i] = actualExposure;
			m_currentGain[i] = actualGain;
			m_aeFailureCount[i] = 0;
		}
		else if (++m_aeFailureCount[i] >= 3)
		{
			disableAutoBrightness(i, QStringLiteral("连续3次下发或回读失败；其它相机继续工作"));
		}

		if (adjustment.changed || ++m_aeHoldLogCounter[i] >= 10)
		{
			m_aeHoldLogCounter[i] = 0;
			qInfo() << m_camInfor[i].Name
				<< QStringLiteral("AE亮度/范围") << adjustment.brightness
				<< "/" << m_autoMin[i] << "~" << m_autoMax[i]
				<< QStringLiteral("曝光") << actualExposure
				<< QStringLiteral("增益") << actualGain
				<< QStringLiteral("下发回读") << (setOk && readOk ? QStringLiteral("正常") : QStringLiteral("失败"));
		}
	}
}
void QShowThd::Capture(BYTE* pBits, int w, int h, QString imgName)
{
	// 准备路径
	QString acq_img;
	acq_img += "D:\\";
	acq_img += imgName;

	vector<int>compression_params;
	compression_params.push_back(cv::IMWRITE_JPEG_QUALITY); // PNG格式图片的压缩级别
	compression_params.push_back(95);

	 
	char ImgName_c[256];
	strcpy(ImgName_c, acq_img.toLocal8Bit().data());
 	Mat mat(h, w, CV_8U, pBits);
	imwrite(ImgName_c, mat, compression_params);

 
}
