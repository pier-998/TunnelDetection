//#include "StdAfx.h"
#include "CDiDo.h"
#include "ED1Cover.h"
//#include "bdaqctrl.h"
CDiDo::CDiDo(void)
{
	// Step 1: create 'InstantDoCtrl' object
	m_instantDoCtrl = Automation::BDaq::AdxInstantDoCtrlCreate();
	m_bOpenTrueOrCloseFalse = FALSE;
 	 
}


CDiDo::~CDiDo(void)
{
	// Step 4: close device and release any allocated resource.
	if (!m_instantDoCtrl) return;
	m_instantDoCtrl->Cleanup();

	// Step 5: destroy the object
	m_instantDoCtrl->Dispose();
}
BOOL CDiDo::InitDiDo(int devnum)
{
    std::lock_guard<std::recursive_mutex> guard(m_ioMutex);
    m_ready = false;
    if (!m_instantDoCtrl) {
        m_lastError = QStringLiteral("无法创建 PCI-1761 数字输出控制器");
        return FALSE;
    }
    Automation::BDaq::DeviceInformation devInfoDO(devnum);
    if (!CheckError(m_instantDoCtrl->setSelectedDevice(devInfoDO))) {
        m_lastError = QStringLiteral("PCI-1761 设备号 %1 初始化失败：%2")
                          .arg(devnum).arg(m_lastError);
        return FALSE;
    }
    m_ready = true;
    m_lastError.clear();
    return TRUE;
}
int CDiDo::SendEd1Command(bool open, unsigned char lights)
{
    // 只让发送线程占用数字输出端口，避免照明更新插入双脉冲之间。
    std::lock_guard<std::recursive_mutex> guard(m_ioMutex);
    ED1Cover::Clock clock;
    clock.waitUntil(m_nextEd1);
    const auto started = clock.now();
    QString firstDaq;
    auto read = [this, &firstDaq](unsigned char& value) {
        if (ReadValue(value)) return true;
        if (firstDaq.isEmpty()) firstDaq = m_lastError;
        return false;
    };
    auto write = [this, &firstDaq](unsigned char value) {
        if (CheckError(m_instantDoCtrl->Write(0, 1, &value))) return true;
        if (firstDaq.isEmpty()) firstDaq = m_lastError;
        return false;
    };
    const auto r = ED1Cover::transmit(open, lights, clock, read, write);
    const auto ended = clock.now();
    m_nextEd1 = ended + std::chrono::milliseconds(r.step ? 350 : ED1Cover::spacingMs);
    qInfo() << "ED1 STABLE R7" << (open ? "OPEN" : "CLOSE") << "TX ms"
            << std::chrono::duration_cast<std::chrono::milliseconds>(ended - started).count()
            << "result" << r.step << "segments ms" << r.periods[0] << r.periods[1] << r.periods[2]
            << "reads" << r.attempts[0] << r.attempts[1] << r.attempts[2] << r.attempts[3]
            << "read errors" << r.transientErrors[0] << r.transientErrors[1]
            << r.transientErrors[2] << r.transientErrors[3];
    if (r.step == 0) {
        m_lastError.clear();
        return 0;
    }
    const QString steps[] = {QString(), QStringLiteral("第一次吸合"), QStringLiteral("第一次释放"),
                             QStringLiteral("第二次吸合"), QStringLiteral("第二次释放"), QString(),
                             QStringLiteral("初始 R7"), QStringLiteral("发送前读取")};
    auto describe = [](const ED1Cover::Check& c) -> QString {
        using F = ED1Cover::Fault;
        switch (c.fault) {
        case F::Write: return QStringLiteral("写入失败");
        case F::Read: return QStringLiteral("连续 %1 次读取失败").arg(c.reads);
        case F::Mismatch: return QStringLiteral("回读不一致，期望 0x%1，实读 0x%2")
                .arg(int(c.expected), 2, 16, QChar('0')).arg(int(c.actual), 2, 16, QChar('0'));
        case F::Unstable: return QStringLiteral("回读不稳定，未连续两次通过");
        case F::Late: return QStringLiteral("脉冲计时超限");
        case F::NotIdle: return QStringLiteral("发送前已吸合，取消发码");
        case F::Exception: return QStringLiteral("板卡接口异常");
        default: return QStringLiteral("回读通过");
        }
    };
    m_lastError = steps[r.step] + QStringLiteral("，") + describe(r.check);
    if (r.recovery) {
        if (r.release.fault == ED1Cover::Fault::None)
            m_lastError += QStringLiteral("，R7 输出位回读为 0");
        else
            m_lastError += QStringLiteral("，R7 释放未确认，") + describe(r.release);
    }
    if (!firstDaq.isEmpty()) m_lastError += QStringLiteral("，") + firstDaq;
    qWarning().noquote() << "ED1" << m_lastError;
    return r.step;
}

BOOL CDiDo::UpdateBits(unsigned char setBits, unsigned char clearBits)
{
    std::lock_guard<std::recursive_mutex> guard(m_ioMutex);
    unsigned char portData = 0;
    // 读失败必须停止，不能用默认的 0 覆盖整个端口。
    if (!ReadValue(portData)) return FALSE;
    const auto value = static_cast<unsigned char>((portData & ~clearBits) | setBits);
    return WriteValue(value);
}
BOOL CDiDo::JieTongCmd(unsigned char bValue)
{
    return UpdateBits(bValue, 0);
}
BOOL CDiDo::DuankaiCmd(unsigned char bCmd)
{
    return UpdateBits(0, bCmd);
}
BOOL CDiDo::WriteValue(unsigned char bValue)
{
    std::lock_guard<std::recursive_mutex> guard(m_ioMutex);
    if (!m_ready) {
        if (m_lastError.isEmpty()) m_lastError = QStringLiteral("PCI-1761 尚未初始化");
        return FALSE;
    }
    if (!CheckError(m_instantDoCtrl->Write(0, 1, &bValue))) return FALSE;
    Sleep(30);
    unsigned char actual = 0;
    if (!CheckError(m_instantDoCtrl->Read(0, 1, &actual))) return FALSE;
    if (actual != bValue) {
        m_lastError = QStringLiteral("PCI-1761 输出回读不一致：写入 0x%1，回读 0x%2")
                          .arg(bValue, 2, 16, QChar('0')).arg(actual, 2, 16, QChar('0'));
        return FALSE;
    }
    m_lastError.clear();
    return TRUE;
}
BOOL CDiDo::CheckError(Automation::BDaq::ErrorCode errorCode)
{
    if (errorCode == Automation::BDaq::Success) return TRUE;
    m_lastError = QStringLiteral("DAQ 错误 0x%1").arg(static_cast<unsigned int>(errorCode), 8, 16, QChar('0'));
    qWarning().noquote() << m_lastError;
    return FALSE;
}
BOOL CDiDo::ReadValue(unsigned char &bValue)
{
    std::lock_guard<std::recursive_mutex> guard(m_ioMutex);
    if (!m_ready) {
        if (m_lastError.isEmpty()) m_lastError = QStringLiteral("PCI-1761 尚未初始化");
        return FALSE;
    }
    return CheckError(m_instantDoCtrl->Read(0, 1, &bValue));
}

BOOL CDiDo::ClosePCI1761(void)
{
	DuankaiCmd(CDiDo::A_Camera00_01_02_R0_0x01);

	DuankaiCmd(CDiDo::A_Camera01_20_21_R3_0x08);
	DuankaiCmd(CDiDo::A_Camera02_23_24_R4_0x10);
	DuankaiCmd(CDiDo::A_Camera07_25_26_R5_0x20);
	DuankaiCmd(CDiDo::A_Camera08_27_28_R6_0x40);

	DuankaiCmd(CDiDo::B_Camera03_20_21_R3_0x08);
	DuankaiCmd(CDiDo::B_Camera04_23_24_R4_0x10);
	DuankaiCmd(CDiDo::B_Camera05_25_26_R5_0x20);
	DuankaiCmd(CDiDo::B_Camera06_27_28_R6_0x40);

	return TRUE;
}

void CDiDo::SetOpenTrueOrCloseFalse(BOOL bflg)
{
	m_bOpenTrueOrCloseFalse = bflg;
}
BOOL CDiDo::StartMonitor(void)
{
 	m_bFlag = true;
	hEvent = CreateEvent(NULL,FALSE,FALSE,NULL);
	if(hEvent == INVALID_HANDLE_VALUE) return FALSE;
//	m_hThread = (HANDLE)_beginthreadex(NULL, 0, PreLoadThread, this, 0, NULL);
	return TRUE;
}
unsigned int WINAPI CDiDo::PreLoadThread(void* pParameter)
{
	CDiDo* pThis = (CDiDo*)pParameter;
	pThis->PreLoad();
//	_endthreadex(0);
	return 0;
}
void CDiDo::PreLoad()
{
	while(m_bFlag)
	{
		WaitForSingleObject(hEvent, TIMEINTERVAL);

		if (m_bOpenTrueOrCloseFalse)
		{
			// 断开继电器
			//	int
		}
		else
		{
			// 闭合继电器
		}

	 
	}
}

void CDiDo::get1761xuhao()
{
	if (!m_instantDoCtrl) return;
	Automation::BDaq::Array<Automation::BDaq::DeviceTreeNode>* sptedDevices = m_instantDoCtrl->getSupportedDevices();
	if (!sptedDevices || sptedDevices->getCount() == 0)
	{
		return;
 	}
	else 
	{
		int deviceCount = 0;
		for (int i = 0; i < sptedDevices->getCount(); ++i)
		{
			Automation::BDaq::DeviceTreeNode const & node = sptedDevices->getItem(i);
			qDebug("%d, %s\n", node.DeviceNumber, node.Description);

			Automation::BDaq::DeviceInformation devInfo(node.DeviceNumber);
		 
 
		}
	 
	}
 

 
}
