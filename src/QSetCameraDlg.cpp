#include "QSetCameraDlg.h"
#include "ui_QSetCameraDlg.h"
#include <QCoreApplication>
#include <QSaveFile>
#include "ModernWidgets.h"
#include "CameraUiHelper.h"
#include <QGridLayout>
#include <QScrollArea>
#include <QButtonGroup>
#include <QLineEdit>
#include <QTimer>
#include <QMessageBox>
#include <QDebug>
#include <QAction>
#include <QPainter>
#include <QShowEvent>
#include <QScreen>
#include <QGuiApplication>
#include <QWindow>

QSetCameraDlg::QSetCameraDlg(QWidget *parent)
    : QDialog(parent), ui(new Ui::QSetCameraDlg)
{
    ui->setupUi(this);
    setStyleSheet(ModernStyle::sheet());
    setWindowTitle(QStringLiteral("相机曝光与参数设置"));
    resize(1200, 680);
    setMinimumSize(780, 0);
    setStyleSheet(ModernStyle::sheet() + QStringLiteral(R"QSS(
QFrame[uiRole="cameraInfo"] { background: #EAF1F7; border: none; border-radius: 8px; }
QLineEdit[uiRole="cameraMetric"] { background: transparent; border: none; padding: 0; color: #334155; }
QLineEdit[uiRole="cameraAdjust"] { background: white; }
QLineEdit[uiRole="cameraAdjust"]:read-only { background: #E2E8F0; color: #475569; border-color: #CBD5E1; }
)QSS"));
    using ModernWidgets::label;
    auto *root = ModernWidgets::page(this);
    root->addWidget(label(QStringLiteral("相机曝光与参数"), "pageTitle", this));
    root->addWidget(label(QStringLiteral("设备控制  /  相机设置"), "muted", this));

    auto *modeBox = new QGroupBox(this);
    auto *modeLayout = ModernWidgets::panel(modeBox);
    auto *modeRow = new QHBoxLayout;
    modeRow->setSpacing(8);
    modeRow->addWidget(label(QStringLiteral("亮度模式"), "sectionTitle", modeBox));

    // 保留原有单选控件及信号接口，按钮仅作为可见操作入口。
    m_radioManual = new QRadioButton(modeBox);
    m_radioAuto = new QRadioButton(modeBox);
    m_radioManual->hide(); m_radioAuto->hide();
    auto *modeGroup = new QButtonGroup(this);
    modeGroup->addButton(m_radioManual); modeGroup->addButton(m_radioAuto);
    m_radioManual->setChecked(true);
    auto *manual = new QPushButton(QStringLiteral("手动亮度"), modeBox);
    auto *automatic = new QPushButton(QStringLiteral("自动亮度"), modeBox);
    automatic->setToolTip(QStringLiteral("隧道检测：洞外保持洞内稳定参数，洞内自动调节；手动检测按开始/停止采集控制。"));
    ModernWidgets::stylePair(manual, automatic);
    ModernWidgets::setPairSelection(manual, automatic, 1);
    modeRow->addWidget(manual); modeRow->addWidget(automatic);
    manual->setMinimumWidth(140); automatic->setMinimumWidth(140);
    auto *modeHint = label(QStringLiteral("手动模式下可设置曝光和增益；自动模式下由系统自动调整。"), "muted", modeBox);
    modeHint->setWordWrap(true); modeRow->addWidget(modeHint, 1);
    modeLayout->addLayout(modeRow); root->addWidget(modeBox);
    connect(manual, &QPushButton::clicked, m_radioManual, [this]{ m_radioManual->setChecked(true); });
    connect(automatic, &QPushButton::clicked, m_radioAuto, [this]{ m_radioAuto->setChecked(true); });
    connect(m_radioAuto, &QRadioButton::toggled, this, &QSetCameraDlg::onBrightnessModeChanged);
    connect(m_radioAuto, &QRadioButton::toggled, this, [manual, automatic](bool on){
        ModernWidgets::setPairSelection(manual, automatic, on ? 0 : 1);
    });

    m_scroll = new QScrollArea(this);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setStyleSheet(QStringLiteral(
        "QScrollArea, QWidget#cameraScrollViewport, QWidget#cameraScrollContent { background: transparent; border: none; }"));
    m_scroll->viewport()->setObjectName("cameraScrollViewport");
    m_scroll->viewport()->setAutoFillBackground(false);
    root->addWidget(m_scroll, 1);
    for (int i = 0; i < MAXCAMNUM; ++i) m_cam[i] = nullptr;
    rebuildCameraCards();
    timerprogress_freg = new QTimer(this);
    connect(timerprogress_freg, &QTimer::timeout, this, &QSetCameraDlg::timerUpDate_freg);
    timerprogress_freg->start(10);
    timerprogress_deque = new QTimer(this);
    connect(timerprogress_deque, &QTimer::timeout, this, &QSetCameraDlg::timerUpDate_deque);
    timerprogress_deque->start(10);
    g_autoBrightnessEnabled.store(false);
}

void QSetCameraDlg::rebuildCameraCards()
{
    using ModernWidgets::label;
    delete m_scroll->takeWidget();
    auto *content = new QWidget;
    content->setObjectName("cameraScrollContent");
    content->setAutoFillBackground(false);
    auto *grid = new QGridLayout(content);
    grid->setAlignment(Qt::AlignTop);
    grid->setContentsMargins(0, 0, 0, 0); grid->setSpacing(14);
    const int count = qBound(0, int(g_program_setInfor.CameraNumber), int(MAXCAMNUM));
    m_cardCount = count;
    const int columns = 2;
    for (int i = 0; i < MAXCAMNUM; ++i) {
        m_name[i] = m_exposureRange[i] = m_gainRange[i] = nullptr;
        LineEdit_us[i] = LineEdit_gain[i] = LineEdit_Frequency[i] = nullptr;
        LineEdit_DeqShow[i] = LineEdit_DeqSave[i] = LineEdit_DeqSet[i] = nullptr;
    }
    // Draw a small lock icon without relying on external resources or fonts.
    QPixmap lockPixmap(16, 16); lockPixmap.fill(Qt::transparent);
    { QPainter painter(&lockPixmap); painter.setRenderHint(QPainter::Antialiasing);
      painter.setPen(QPen(QColor("#64748B"), 1.5)); painter.setBrush(Qt::NoBrush);
      painter.drawRoundedRect(QRectF(3,7,10,7), 1,1);
      painter.drawArc(QRectF(5,2,6,10), 0, 180*16); }
    for (int i = 0; i < count; ++i) {
        auto *card = new QGroupBox(content);
        auto *v = ModernWidgets::panel(card);
        auto *header = new QHBoxLayout;
        auto *name = label(CameraUiHelper::displayName(g_cameraInfor[i].Name), "sectionTitle", card);
        m_name[i] = name;
        name->setToolTip(g_cameraInfor[i].Name); header->addWidget(name); header->addStretch();
        auto metric = [&](const QString &title, QLineEdit *&field, int width) {
            header->addWidget(label(title, "muted", card));
            field = new QLineEdit(card); field->setReadOnly(true); field->setFocusPolicy(Qt::NoFocus);
            ModernWidgets::role(field, "cameraMetric"); field->setFixedWidth(width);
            field->setPlaceholderText(QStringLiteral("—")); header->addWidget(field);
        };
        metric(QStringLiteral("行频："), LineEdit_Frequency[i], 104);
        metric(QStringLiteral("显示队列："), LineEdit_DeqShow[i], 38);
        metric(QStringLiteral("存储队列："), LineEdit_DeqSave[i], 38);
        v->addLayout(header);
        auto *line = new QFrame(card); line->setFrameShape(QFrame::HLine); line->setStyleSheet("color:#E2E8F0;"); v->addWidget(line);
        auto *body = new QHBoxLayout; body->setSpacing(14);
        auto *form = new QGridLayout; form->setSpacing(8); form->setColumnStretch(1,1);
        auto edit = [&](int row, const QString &title, QLineEdit *&field, void (QSetCameraDlg::*slot)(), const QString &range, QLabel *&rangeLabel) {
            form->addWidget(new QLabel(title, card), row, 0);
            field = new QLineEdit(card); field->setMinimumWidth(75); field->setMinimumHeight(34);
            ModernWidgets::role(field, "cameraAdjust"); form->addWidget(field,row,1);
            auto *button = new QPushButton(QStringLiteral("设置"), card);
            button->setObjectName(QString::number(i)); ModernWidgets::styleButton(button);
            connect(button, &QPushButton::clicked, this, slot); form->addWidget(button,row,2);
            rangeLabel = label(range,"muted",card);
            form->addWidget(rangeLabel,row+1,1,1,2);
            auto *lock = field->addAction(QIcon(lockPixmap), QLineEdit::TrailingPosition); lock->setVisible(false);
            const bool autoMode = m_radioAuto->isChecked();
            field->setReadOnly(autoMode); lock->setVisible(autoMode); button->setEnabled(!autoMode);
            QLineEdit *input = field;
            connect(m_radioAuto,&QRadioButton::toggled,card,[input,button,lock](bool on){
                input->setReadOnly(on); lock->setVisible(on); button->setEnabled(!on);
                input->style()->unpolish(input); input->style()->polish(input); input->update();
            });
        };
        edit(0,QStringLiteral("曝光 (μs)"),LineEdit_us[i],&QSetCameraDlg::pb_setus_Button,
             QStringLiteral("范围：%1 – %2").arg(g_cameraInfor[i].ExposureTimeMin).arg(g_cameraInfor[i].ExposureTimeMax), m_exposureRange[i]);
        edit(2,QStringLiteral("增益"),LineEdit_gain[i],&QSetCameraDlg::pb_setgain_Button,
             QStringLiteral("范围：%1 – %2").arg(g_cameraInfor[i].GainMin).arg(g_cameraInfor[i].GainMax), m_gainRange[i]);
        body->addLayout(form, 3);
        auto *sep = new QFrame(card); sep->setFrameShape(QFrame::VLine); sep->setStyleSheet("color:#E2E8F0;"); body->addWidget(sep);
        auto *info = new QFrame(card); ModernWidgets::role(info,"cameraInfo");
        auto *iv = new QVBoxLayout(info); iv->setContentsMargins(12,10,12,10);
        iv->addWidget(label(QStringLiteral("相机信息"),"sectionTitle",info));
        iv->addWidget(label(QStringLiteral("内触发行频"),"muted",info));
        auto *debug = new QHBoxLayout;
        LineEdit_DeqSet[i] = new QLineEdit(info); LineEdit_DeqSet[i]->setMinimumWidth(75); LineEdit_DeqSet[i]->setMinimumHeight(34);
        debug->addWidget(LineEdit_DeqSet[i],1);
        auto *set = new QPushButton(QStringLiteral("设置"),info); ModernWidgets::styleButton(set); set->setObjectName(QString::number(i));
        connect(set,&QPushButton::clicked,this,&QSetCameraDlg::pb_setfreg_Button); debug->addWidget(set); iv->addLayout(debug); iv->addStretch();
        body->addWidget(info,2); v->addLayout(body);
        grid->addWidget(card,i/columns,i%columns);
    }
    if (!count) grid->addWidget(label(QStringLiteral("当前未配置相机"),"muted",content),0,0);
    grid->setColumnStretch(0,1); grid->setColumnStretch(1,1);
    m_scroll->setWidget(content);
    content->ensurePolished();
    grid->activate();
}

void QSetCameraDlg::refreshLimitLabels()
{
    for (int i = 0; i < m_cardCount; ++i) {
        const auto& cfg = g_cameraInfor[i];
        m_exposureRange[i]->setText(QStringLiteral("范围：%1 – %2").arg(cfg.ExposureTimeMin).arg(cfg.ExposureTimeMax));
        m_gainRange[i]->setText(QStringLiteral("范围：%1 – %2").arg(cfg.GainMin).arg(cfg.GainMax));
    }
}

void QSetCameraDlg::refreshCameraConfig()
{
    const int count = qBound(0, int(g_program_setInfor.CameraNumber), int(MAXCAMNUM));
    if (count != m_cardCount) rebuildCameraCards();
    refreshLimitLabels();
    for (int i = 0; i < count; ++i) {
        const auto &cfg = g_cameraInfor[i];
        m_name[i]->setText(CameraUiHelper::displayName(cfg.Name));
        m_name[i]->setToolTip(cfg.Name);
        if (!cfg.Name.trimmed().isEmpty()) {
            LineEdit_us[i]->setText(QString::number(cfg.ExposureTime, 'f', 0));
            LineEdit_gain[i]->setText(QString::number(cfg.Gain));
            LineEdit_DeqSet[i]->setText(QString::number(cfg.LineFreq));
        }
    }
    show_us();
    show_gain();
}

void QSetCameraDlg::fitCameraWindow()
{
    ensurePolished();
    auto *content = m_scroll->widget();
    content->layout()->activate();
    layout()->activate();
    QScreen *screen = windowHandle() ? windowHandle()->screen() : QGuiApplication::primaryScreen();
    const int maxHeight = screen ? qMax(1, screen->availableGeometry().height() - 70) : 900;
    const int chrome = layout()->sizeHint().height() - m_scroll->sizeHint().height();
    const int desired = chrome + content->layout()->sizeHint().height() + 4;
    resize(width(), qMin(maxHeight, qMax(layout()->minimumSize().height(), desired)));
}

void QSetCameraDlg::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    refreshCameraConfig();
    fitCameraWindow();
}

// 手动/自动亮度切换：仅翻转全局总开关，其余逻辑全在 QShowThd 门控内，
// 关闭时对既有流程零影响。
void QSetCameraDlg::onBrightnessModeChanged()
{
	g_autoBrightnessEnabled.store(m_radioAuto->isChecked());
}

QSetCameraDlg::~QSetCameraDlg()
{
    delete ui;
}

void QSetCameraDlg::show_us()
{
	//get所有相机的曝光
	for (int i = 0; i < g_program_setInfor.CameraNumber && i < m_cardCount && i < MAXCAMNUM; i++)
	{
		if (m_cam[i] != NULL)
		{
			double dtmp = -2;
 			if (m_cam[i]->GetExpTime(dtmp))
			{
				qDebug() << g_cameraInfor[i].Name << QStringLiteral("获取曝光：") << dtmp;
 				LineEdit_us[i]->setText(QString::number(dtmp, 'f', 0));
				
			}
			else
				qDebug() << g_cameraInfor[i].Name << QStringLiteral("获取曝光失败：") << dtmp;
		}
	}
}
void QSetCameraDlg::show_gain()
{
	//get所有相机的增益
	for (int i = 0; i < g_program_setInfor.CameraNumber && i < m_cardCount && i < MAXCAMNUM; i++)
	{
		if (m_cam[i] != NULL)
		{
			double dtmp = -2;
			if (m_cam[i]->GetCamGain(dtmp))
			{
				qDebug() << g_cameraInfor[i].Name << QStringLiteral("获取增益：") << dtmp;
				LineEdit_gain[i]->setText(QString::number(dtmp, 'f', 0));

			}
			else
				qDebug() << g_cameraInfor[i].Name << QStringLiteral("获取增益失败：") << dtmp;
		}
	}
}
void QSetCameraDlg::show_Frequency()
{
	//get所有相机的增益
	for (int i = 0; i < g_program_setInfor.CameraNumber && i < m_cardCount && i < MAXCAMNUM; i++)
	{
		if (m_cam[i] != NULL)
		{
			double dtmp = -2;
			if (m_cam[i]->GetCamFreg(dtmp))
			{
			//	qDebug() << g_cameraInfor[i].Name << QStringLiteral("获取行频：") << dtmp;
				LineEdit_Frequency[i]->setText(QString::number(dtmp, 'f', 6));

			}
			else
				qDebug() << g_cameraInfor[i].Name << QStringLiteral("获取行频失败：") << dtmp;
		}
	}
}
void QSetCameraDlg::timerUpDate_freg()
{
	show_Frequency();
}
void QSetCameraDlg::setCamera(ICamera *pDel[])
{
    const int count = qBound(0, int(g_program_setInfor.CameraNumber), int(MAXCAMNUM));
    for (int i = 0; i < MAXCAMNUM; ++i)
        m_cam[i] = (pDel && i < count) ? pDel[i] : nullptr;
    refreshCameraConfig();
    if (isVisible()) fitCameraWindow();
}
void QSetCameraDlg::pb_setus_Button()
{
	if (g_autoBrightnessEnabled.load())
	{
		QMessageBox::information(this, QStringLiteral("自动亮度"), QStringLiteral("请先切换到手动亮度，再设置曝光。"));
		return;
	}
	//取得相机序号
	QObject *object = QObject::sender();
	QPushButton *push_button = qobject_cast<QPushButton *>(object);
	QString object_name = push_button->objectName();
	int iChl_num = object_name.toInt();

	//取得具体曝光值
  	int iValue_us = LineEdit_us[iChl_num]->text().toInt();
	if ((iValue_us < g_cameraInfor[iChl_num].ExposureTimeMin) || (iValue_us > g_cameraInfor[iChl_num].ExposureTimeMax))
	{
		//提示超限，重新设置
		QString strcontext = QString(QStringLiteral("请将曝光值设置为%1≤u≤%2范围之内")).arg(g_cameraInfor[iChl_num].ExposureTimeMin).arg(g_cameraInfor[iChl_num].ExposureTimeMax);
		QMessageBox::StandardButton reply;
		reply = QMessageBox::question(this, QStringLiteral("敬请注意"),
			strcontext,
			QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
		return;
	}

	set_camera_us(iChl_num, iValue_us);
}
void QSetCameraDlg::set_camera_us(int icam,int ivalue)
{
	if (m_cam[icam] != NULL)
	{
 		if (m_cam[icam]->SetExpTime(ivalue))
		{
			double actualValue = 0.0;
			if (!m_cam[icam]->GetExpTime(actualValue))
			{
				qDebug() << g_cameraInfor[icam].Name << QStringLiteral("曝光回读失败，未保存配置：") << ivalue;
				return;
			}

			g_cameraInfor[icam].ExposureTime = actualValue;
			const QString value = QString::number(actualValue, 'f', 2);
			if (!saveManualCameraValue(icam, "ExposureTime", value))
			{
				QMessageBox::warning(this, QStringLiteral("保存失败"),
					QStringLiteral("曝光已写入相机，但未能保存到 Config.xml。"));
				return;
			}
			LineEdit_us[icam]->setText(QString::number(actualValue, 'f', 0));
			qDebug() << g_cameraInfor[icam].Name << QStringLiteral("曝光已设置并保存：") << actualValue;
 	 	}
		else
			qDebug() << g_cameraInfor[icam].Name << QStringLiteral("设置曝光失败：") << ivalue;
	}
}
 
void QSetCameraDlg::pb_setgain_Button()
{
	if (g_autoBrightnessEnabled.load())
	{
		QMessageBox::information(this, QStringLiteral("自动亮度"), QStringLiteral("请先切换到手动亮度，再设置增益。"));
		return;
	}
	//取得相机序号
	QObject *object = QObject::sender();
	QPushButton *push_button = qobject_cast<QPushButton *>(object);
	QString object_name = push_button->objectName();
	int iChl_num = object_name.toInt();

	//取得具体增益值
	int iValue_gain = LineEdit_gain[iChl_num]->text().toInt();
	if ((iValue_gain < g_cameraInfor[iChl_num].GainMin) || (iValue_gain > g_cameraInfor[iChl_num].GainMax))
	{
		//提示超限，重新设置
		QString strcontext = QString(QStringLiteral("请将增益值设置为%1≤u≤%2范围之内")).arg(g_cameraInfor[iChl_num].GainMin).arg(g_cameraInfor[iChl_num].GainMax);
 		QMessageBox::StandardButton reply;
		reply = QMessageBox::question(this, QStringLiteral("敬请注意"),
			strcontext,
			QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
		return;
	}
	set_camera_gain(iChl_num, iValue_gain);
}
void QSetCameraDlg::set_camera_gain(int icam, int ivalue)
{
	if (m_cam[icam] != NULL)
	{
		if (m_cam[icam]->SetCamGain(ivalue))
		{
			double actualValue = 0.0;
			if (!m_cam[icam]->GetCamGain(actualValue))
			{
				qDebug() << g_cameraInfor[icam].Name << QStringLiteral("增益回读失败，未保存配置：") << ivalue;
				return;
			}

			g_cameraInfor[icam].Gain = actualValue;
			if (!saveManualCameraValue(icam, "Gain", QString::number(actualValue, 'f', 2)))
			{
				QMessageBox::warning(this, QStringLiteral("保存失败"),
					QStringLiteral("增益已写入相机，但未能保存到 Config.xml。"));
				return;
			}
			LineEdit_gain[icam]->setText(QString::number(actualValue, 'f', 0));
			qDebug() << g_cameraInfor[icam].Name << QStringLiteral("增益已设置并保存：") << actualValue;
		}
		else
			qDebug() << g_cameraInfor[icam].Name << QStringLiteral("设置增益失败：") << ivalue;
	}
}

bool QSetCameraDlg::saveManualCameraValue(int cameraIndex, const char *valueName, const QString &value)
{
	const QString configPath = QCoreApplication::applicationDirPath() + "/Config.xml";
	TiXmlDocument document(configPath.toLocal8Bit().constData());
	if (!document.LoadFile())
		return false;

	TiXmlElement *root = document.RootElement();
	TiXmlElement *cameraData = root ? root->FirstChildElement("camera_data") : NULL;
	// Match the configured device name, not the display number or XML suffix.
	if (!cameraData || cameraIndex < 0 || cameraIndex >= MAXCAMNUM ||
	    cameraIndex >= g_program_setInfor.CameraNumber)
		return false;
	const QString configuredName = g_cameraInfor[cameraIndex].Name.trimmed();
	if (configuredName.isEmpty()) return false;
	TiXmlElement *camera = nullptr;
	for (TiXmlElement *node = cameraData->FirstChildElement(); node;
	     node = node->NextSiblingElement())
	{
		TiXmlElement *name = node->FirstChildElement("Name");
		if (!name || !name->GetText()) continue;
		if (QString::fromUtf8(name->GetText()).trimmed() != configuredName) continue;
		if (camera) return false; // Ambiguous identity: do not write.
		camera = node;
	}
	if (!camera) return false;

	TiXmlElement *element = camera->FirstChildElement(valueName);
	if (element == NULL)
	{
		element = new TiXmlElement(valueName);
		camera->LinkEndChild(element);
	}
	if (element->FirstChild() != NULL)
		element->FirstChild()->SetValue(value.toLocal8Bit().constData());
	else
		element->LinkEndChild(new TiXmlText(value.toLocal8Bit().constData()));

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
	return output.commit();
}

void QSetCameraDlg::pb_setfreg_Button()
{
	//取得相机序号
	QObject *object = QObject::sender();
	QPushButton *push_button = qobject_cast<QPushButton *>(object);
	QString object_name = push_button->objectName();
	int iChl_num = object_name.toInt();

	//取得具体内触发行频值
	int iValue_freg= LineEdit_DeqSet[iChl_num]->text().toInt();
// 	if ((iValue_gain < g_cameraInfor[iChl_num].GainMin) || (iValue_gain > g_cameraInfor[iChl_num].GainMax))
// 	{
// 		//提示超限，重新设置
// 		QString strcontext = QString(QStringLiteral("请将增益值设置为%1≤u≤%2范围之内")).arg(g_cameraInfor[iChl_num].GainMin).arg(g_cameraInfor[iChl_num].GainMax);
// 		QMessageBox::StandardButton reply;
// 		reply = QMessageBox::question(this, QStringLiteral("敬请注意"),
// 			strcontext,
// 			QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
// 		return;
// 	}
	set_camera_freg(iChl_num, iValue_freg);
}
void QSetCameraDlg::set_camera_freg(int icam, int ivalue)
{
	if (m_cam[icam] != NULL)
	{
		if (m_cam[icam]->SetCamFreg(ivalue))
		{
			qDebug() << g_cameraInfor[icam].Name << QStringLiteral("内触发行频：") << ivalue;
		}
		else
			qDebug() << g_cameraInfor[icam].Name << QStringLiteral("设置内触发行频失败：") << ivalue;
	}
}

void QSetCameraDlg::timerUpDate_deque()
{
	//get所有相机的显示和存储队列大小
	for (int i = 0; i < g_program_setInfor.CameraNumber && i < m_cardCount && i < MAXCAMNUM; i++)
	{
		if (m_cam[i] != NULL)
		{
			LineEdit_DeqShow[i]->setText(QString::number(m_cam[i]->get_ImgDeqShow_Size(), 'f', 0));
			LineEdit_DeqSave[i]->setText(QString::number(m_cam[i]->get_ImgDeqSave_Size(), 'f', 0));
 		}
	}

	// C1：自动亮度模式下，把相机实际曝光/增益实时回显到界面，
	// 让用户看到 AE 动态调整过程。手动模式不刷新，保留用户手填值。
	if (g_autoBrightnessEnabled.load())
	{
		// 队列显示仍保持原来的10ms刷新；相机参数回读在自动模式下降到500ms一次，
		// 避免UI线程以100Hz并发访问海康/DALSA参数节点。
		if (++m_autoStatusRefreshCounter >= 50)
		{
			m_autoStatusRefreshCounter = 0;
			show_us();
			show_gain();
		}
	}
	else
	{
		m_autoStatusRefreshCounter = 0;
	}
}
