//#include "StdAfx.h"
#include "CDiDo.h"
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
