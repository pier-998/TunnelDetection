//#include "stdafx.h"
#include "QShowThd.h"
#include "RuntimeConfig.h"
#include <QCoreApplication>
#include <QSaveFile>
#include <QIODevice>
#include <QByteArray>
#include <vector>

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
		m_autoMin[i] = 75.0;
		m_autoMax[i] = 175.0;
		m_aeCounter[i] = 0;
		m_aeInterval[i] = 1;
		m_aeFailureCount[i] = 0;
		m_aeHoldLogCounter[i] = 0;
		m_autoReady[i] = false;
		m_autoOverrideActive[i] = false;
	}
}

QShowThd::~QShowThd()
{
	stopThd();
	for (int i = 0; i < MAXCAMNUM; ++i)
		delete[] pDataBuffer[i];
}
void QShowThd::configureLimits(int i)
{
	m_autoMin[i] = std::clamp(m_camInfor[i].AutoBrightnessMin, 1.0, 253.0);
	m_autoMax[i] = std::clamp(m_camInfor[i].AutoBrightnessMax,
		m_autoMin[i] + 1.0, 254.0);
	m_aeInterval[i] = std::clamp(m_camInfor[i].AutoBrightnessInterval, 1, 30);
	m_aec[i].configure(m_autoMin[i], m_autoMax[i],
		m_camInfor[i].AutoBrightnessMaxStepRatio,
		m_camInfor[i].AutoBrightnessTrimPercent);
}

void QShowThd::setCamera(ICamera *pDel[], CAMERAINFORSTRUCT camInfor[])
{
	for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
	{
		m_cam[i] = pDel[i];
		m_camInfor[i] = camInfor[i];
		configureLimits(i);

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
    const auto now = std::chrono::steady_clock::now();
    const bool expired = m_requestedExposureContext.tunnelRow >= 0 &&
        now - m_exposureRefresh >= TunnelExposureContext::refreshLimit;
    m_exposureRefresh = now;
    if (!expired && context.sameGate(m_requestedExposureContext)) return;
    const auto revision = m_requestedExposureContext.revision + 1;
    m_requestedExposureContext = context;
    m_requestedExposureContext.revision = revision;
}

// 调用者持有 m_exposureContextMutex。若界面长时间没有刷新自动窗口，暂停调光。
bool QShowThd::exposurePacketCurrent() const
{
    return g_autoBrightnessEnabled.load() &&
           m_requestedExposureContext.revision == m_activeExposureContext.revision &&
           (m_activeExposureContext.tunnelRow < 0 ||
            std::chrono::steady_clock::now() - m_exposureRefresh < TunnelExposureContext::refreshLimit);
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

        // 由显示线程在两轮处理之间切换上下限。重新进入自动亮度时从相机回读并限幅。
        if (m_limitsChanged.exchange(false))
        {
            if (m_prevAutoEnabled) leaveAutoBrightnessMode();
            std::lock_guard<std::mutex> guard(RuntimeConfig::mutex());
            for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
            {
                RuntimeConfig::Limits::from(g_cameraInfor[i]).apply(m_camInfor[i]);
                configureLimits(i);
            }
        }

		// 模式边沿不依赖图像队列；关闭软件自动亮度时保留最后一次有效曝光/增益。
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
		m_aeCounter[i] = 0;
		m_aeFailureCount[i] = 0;
		m_aeHoldLogCounter[i] = 0;
		m_aec[i].reset();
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
			!std::isfinite(exposure) || !std::isfinite(gain) ||
			m_camInfor[i].ExposureTimeMin <= 0 ||
			m_camInfor[i].ExposureTimeMax < m_camInfor[i].ExposureTimeMin ||
			m_camInfor[i].GainMax < m_camInfor[i].GainMin)
		{
			qWarning() << m_camInfor[i].Name
				<< QStringLiteral("自动亮度启动失败：无法读取有效曝光/增益");
			m_cam[i]->EndSoftwareAutoBrightness();
			m_autoOverrideActive[i] = false;
			continue;
		}

		const double boundedExposure = std::clamp(exposure,
			static_cast<double>(m_camInfor[i].ExposureTimeMin), static_cast<double>(m_camInfor[i].ExposureTimeMax));
		const double boundedGain = std::clamp(gain,
			static_cast<double>(m_camInfor[i].GainMin), static_cast<double>(m_camInfor[i].GainMax));
		if ((std::abs(boundedExposure - exposure) > 0.0001 && !m_cam[i]->SetExpTime(boundedExposure)) ||
			(std::abs(boundedGain - gain) > 0.0001 && !m_cam[i]->SetCamGain(boundedGain)))
		{
			qWarning() << m_camInfor[i].Name << QStringLiteral("自动亮度启动失败：初始曝光/增益超限且无法校正");
			m_cam[i]->EndSoftwareAutoBrightness();
			m_autoOverrideActive[i] = false;
			continue;
		}
		if (!m_cam[i]->GetExpTime(exposure) || !m_cam[i]->GetCamGain(gain) ||
			exposure < m_camInfor[i].ExposureTimeMin || exposure > m_camInfor[i].ExposureTimeMax ||
			gain < m_camInfor[i].GainMin || gain > m_camInfor[i].GainMax)
		{
			qWarning() << m_camInfor[i].Name << QStringLiteral("自动亮度启动失败：校正后参数回读超限");
			m_cam[i]->EndSoftwareAutoBrightness();
			m_autoOverrideActive[i] = false;
			continue;
		}

		m_currentExposure[i] = exposure;
		m_currentGain[i] = gain;
		// 以相机实际回读值作为本次自动调节的起点，并同步运行时配置。
		m_camInfor[i].ExposureTime = exposure;
		m_camInfor[i].Gain = gain;
		g_cameraInfor[i].ExposureTime = exposure;
		g_cameraInfor[i].Gain = gain;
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

		// 自动模式期间的有效参数已经同步到运行时配置；退出时不恢复过期的进入前数值。
		if (m_autoOverrideActive[i])
			m_cam[i]->EndSoftwareAutoBrightness();

		m_autoReady[i] = false;
		m_autoOverrideActive[i] = false;
		m_aec[i].reset();
	}
	m_prevAutoEnabled = false;
	qInfo() << QStringLiteral("自动亮度已关闭，保留最后一次有效曝光/增益");
}

void QShowThd::disableAutoBrightness(int i, const QString& reason)
{
	m_autoReady[i] = false;
	// 不回退到进入自动前的旧参数；保留相机当前可用状态。
	if (m_autoOverrideActive[i])
	{
		m_cam[i]->EndSoftwareAutoBrightness();
		m_autoOverrideActive[i] = false;
	}
	qCritical() << m_camInfor[i].Name << QStringLiteral("自动亮度已停用：") << reason;
}

bool QShowThd::saveAutoExposureConfig(unsigned cameraMask)
{
	if (cameraMask == 0)
		return true;

	std::lock_guard<std::mutex> fileGuard(RuntimeConfig::mutex());
	const QString configPath = QCoreApplication::applicationDirPath() + QStringLiteral("/Config.xml");
	TiXmlDocument document(configPath.toLocal8Bit().constData());
	if (!document.LoadFile())
	{
		qWarning() << QStringLiteral("自动曝光出隧道：无法读取 Config.xml，未保存本次曝光参数") << configPath;
		return false;
	}

	TiXmlElement* root = document.RootElement();
	TiXmlElement* cameraData = root ? root->FirstChildElement("camera_data") : nullptr;
	if (!cameraData)
		return false;

	struct PendingCameraValue
	{
		TiXmlElement* camera;
		int index;
	};
	std::vector<PendingCameraValue> pending;
	for (int i = 0; i < g_program_setInfor.CameraNumber && i < MAXCAMNUM && i < 32; ++i)
	{
		if ((cameraMask & (1u << i)) == 0)
			continue;
		const QString cameraName = m_camInfor[i].Name.trimmed();
		if (cameraName.isEmpty() || !std::isfinite(m_currentExposure[i]) ||
			!std::isfinite(m_currentGain[i]) ||
			m_currentExposure[i] < m_camInfor[i].ExposureTimeMin ||
			m_currentExposure[i] > m_camInfor[i].ExposureTimeMax ||
			m_currentGain[i] < m_camInfor[i].GainMin ||
			m_currentGain[i] > m_camInfor[i].GainMax)
		{
			qWarning() << m_camInfor[i].Name << QStringLiteral("出隧道保存时没有有效回读值，跳过该相机");
			continue;
		}

		TiXmlElement* matched = nullptr;
		for (TiXmlElement* node = cameraData->FirstChildElement(); node; node = node->NextSiblingElement())
		{
			TiXmlElement* name = node->FirstChildElement("Name");
			if (!name || !name->GetText())
				continue;
			if (QString::fromUtf8(name->GetText()).trimmed() != cameraName)
				continue;
			if (matched != nullptr)
				return false; // 相机名称重复时拒绝写入，避免写错通道。
			matched = node;
		}
		if (!matched)
			return false;
		pending.push_back({ matched, i });
	}
	if (pending.empty())
		return true;

	for (const PendingCameraValue& item : pending)
	{
		const int i = item.index;
		auto writeValue = [item](const char* tag, const QString& value) {
			TiXmlElement* element = item.camera->FirstChildElement(tag);
			if (!element)
			{
				element = new TiXmlElement(tag);
				item.camera->LinkEndChild(element);
			}
			element->Clear();
			const QByteArray utf8 = value.toUtf8();
			element->LinkEndChild(new TiXmlText(utf8.constData()));
		};
		writeValue("ExposureTime", QString::number(m_currentExposure[i], 'f', 2));
		writeValue("Gain", QString::number(m_currentGain[i], 'f', 2));
	}

	TiXmlPrinter printer;
	document.Accept(&printer);
	QSaveFile output(configPath);
	if (!output.open(QIODevice::WriteOnly))
		return false;
	if (output.write(printer.CStr(), static_cast<qint64>(printer.Size())) != static_cast<qint64>(printer.Size()))
	{
		output.cancelWriting();
		return false;
	}
	if (!output.commit())
		return false;

	qInfo() << QStringLiteral("自动曝光出隧道：已将本次有效曝光/增益一次性写入 Config.xml，通道掩码") << cameraMask;
	return true;
}

void QShowThd::syncAutoExposureContext()
{
    TunnelExposureContext context;
    {
        std::lock_guard<std::mutex> lock(m_exposureContextMutex);
        context = m_requestedExposureContext;
    }
    if (m_exposureContextInitialized && context.revision == m_activeExposureContext.revision)
        return;

    // 里程跳变或显示线程繁忙时，可能直接从 A 洞读到 B 洞，错过中间的 Hold。
    // 在消费 B 洞图像前结束 A 洞调光，只保存 A 洞有资格调节的通道。
    const auto& old = m_activeExposureContext;
    if (m_exposureContextInitialized && old.exitsTo(context) &&
        !saveAutoExposureConfig(old.cameraMask))
        qWarning() << QStringLiteral("出洞时未能保存曝光和增益，隧道行") << old.tunnelRow + 1;

    for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
    {
        if (!m_autoReady[i]) continue;
        const bool adjusts = context.adjusts(i);
        const bool windowChanged = !m_exposureContextInitialized ||
            old.session != context.session || old.tunnelRow != context.tunnelRow ||
            old.adjusts(i) != adjusts || old.phase != context.phase ||
            (old.sameGate(context) && old.revision != context.revision);
        if (windowChanged)
        {
            // 只重置反馈控制器和测光计数，不改相机当前已生效的曝光/增益。
            m_aec[i].reset();
            m_aeCounter[i] = 0;
            m_aeHoldLogCounter[i] = 0;
            m_aeWarmupPackets[i] = adjusts && context.phase != TunnelExposurePhase::Continuous ? 2 : 0;
        }
    }
    m_activeExposureContext = context;
    m_exposureContextInitialized = true;
    const char* phaseName = context.phase == TunnelExposurePhase::Hold ? "洞外保持" :
        context.phase == TunnelExposurePhase::Adjust ? "洞口调节" :
        context.phase == TunnelExposurePhase::Learn ? "洞内自动调节" : "连续自动亮度";
    qInfo() << QStringLiteral("自动亮度阶段") << QString::fromUtf8(phaseName)
            << QStringLiteral("录制会话") << context.session
            << QStringLiteral("调光台账行（0 表示无自动窗口）") << context.tunnelRow + 1
            << QStringLiteral("通道掩码") << context.cameraMask;
}

void QShowThd::updateAutoBrightness()
{
	for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
	{
		if (!m_autoReady[i] || m_cam[i] == nullptr)
			continue;
		if (!m_activeExposureContext.adjusts(i))
			continue;
        // 读图期间如已出洞或跨洞，丢弃本轮测光资格，图像照常显示和存储。
        {
            std::lock_guard<std::mutex> lock(m_exposureContextMutex);
            if (!exposurePacketCurrent()) return;
        }
        // 入洞/调节区间切换后先让旧图和跨边界拼图通过显示与存储，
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
			qWarning() << m_camInfor[i].Name << QStringLiteral("自动亮度跳过：亮度或参数无效");
			continue;
		}

		bool setOk = true;
		if (adjustment.changed)
		{
            // 计算亮度期间主线程可能已经切换到 Hold。将最后一次检查与本次参数
            // 写入放在同一临界区，避免发布新窗口之后继续下发旧洞的调节结果。
            std::lock_guard<std::mutex> commit(m_exposureContextMutex);
            if (!exposurePacketCurrent()) return;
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
		if (readOk)
		{
			// 以相机回读的实际值作为唯一运行状态，避免部分下发成功后软件状态落后。
			m_currentExposure[i] = actualExposure;
			m_currentGain[i] = actualGain;
			m_camInfor[i].ExposureTime = actualExposure;
			m_camInfor[i].Gain = actualGain;
			g_cameraInfor[i].ExposureTime = actualExposure;
			g_cameraInfor[i].Gain = actualGain;
		}
		if (setOk && readOk)
			m_aeFailureCount[i] = 0;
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
