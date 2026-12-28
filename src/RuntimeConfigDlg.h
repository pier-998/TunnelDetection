#pragma once
// 通过 TunnelDetection.cpp 引入，无需新增 moc / uic / 项目编译项。
#include "Globals.h"
#include "ModernWidgets.h"
#include "RuntimeConfig.h"
#include <QCoreApplication>
#include <QDialog>
#include <QSaveFile>
#include <QScrollArea>
#include <QRegularExpression>
#include <limits>

namespace RuntimeConfig {
inline QString path() {
    return QCoreApplication::applicationDirPath() + QStringLiteral("/Config.xml");
}

inline bool commitXml(TiXmlDocument& document) {
    TiXmlPrinter printer;
    if (!document.Accept(&printer)) return false;
    const qint64 size = static_cast<qint64>(printer.Size());
    QSaveFile output(path());
    return size > 0 && output.open(QIODevice::WriteOnly) &&
           output.write(printer.CStr(), size) == size && output.commit();
}

inline void loadGap(TiXmlDocument& document, TiXmlElement* program, QWidget* parent) {
    auto* node = program->FirstChildElement("AutoCoverGapM");
    bool ok = false;
    const int value = node && node->GetText() ?
        QString::fromUtf8(node->GetText()).trimmed().toInt(&ok) : -1;
    if (ok && value >= 0) {
        g_program_setInfor.AutoCoverGapM = value;
        return;
    }
    g_program_setInfor.AutoCoverGapM = 10000;
    if (!node || !node->GetText() || QString::fromUtf8(node->GetText()).trimmed().isEmpty()) {
        writeToXmlElement(program, "AutoCoverGapM", "10000");
        if (commitXml(document)) return;
        QMessageBox::warning(parent, QStringLiteral("运行配置"),
            QStringLiteral("无法在 Config.xml 中补写隧道间隔。本次使用 10000 米，请检查写入权限。"));
    } else {
        QMessageBox::warning(parent, QStringLiteral("运行配置"),
            QStringLiteral("隧道间隔必须为非负整数。本次使用 10000 米，请从“系统 → 修改配置”修正。"));
    }
}

// 仅迁移旧文件时取原来两个录制距离的和，后续修改提前量或延后量不改变合并距离。
inline int legacyMergeGap(int beforeM, int afterM) {
    const qint64 sum = qint64(beforeM) + qint64(afterM);
    if (sum <= 0) return 0;
    constexpr int upper = (std::numeric_limits<int>::max)();
    return sum > upper ? upper : int(sum);
}

inline void loadMergeGap(TiXmlDocument& doc, TiXmlElement* program, QWidget* parent) {
    auto& p = g_program_setInfor;
    auto* node = program->FirstChildElement("TunnelMergeGapM");
    bool ok = false;
    const int value = node && node->GetText() ?
        QString::fromUtf8(node->GetText()).trimmed().toInt(&ok) : -1;
    if (ok && value >= 0) {
        p.TunnelMergeGapM = value;
        return;
    }
    p.TunnelMergeGapM = legacyMergeGap(p.rukouThreshold, p.chukouThreshold);
    if (!node || !node->GetText() || QString::fromUtf8(node->GetText()).trimmed().isEmpty()) {
        writeToXmlElement(program, "TunnelMergeGapM", QByteArray::number(p.TunnelMergeGapM).constData());
        if (commitXml(doc)) return;
        QMessageBox::warning(parent, QStringLiteral("运行配置"),
            QStringLiteral("未能补写隧道合并距离。本次使用 %1 米，请检查 Config.xml 写入权限。").arg(p.TunnelMergeGapM));
    } else {
        QMessageBox::warning(parent, QStringLiteral("运行配置"),
            QStringLiteral("隧道合并距离须为非负整数。本次使用 %1 米，请在“系统 → 修改配置”中修正。").arg(p.TunnelMergeGapM));
    }
}

class Dialog final : public QDialog {
public:
    explicit Dialog(QWidget* parent) : QDialog(parent) {
        using ModernWidgets::label;
        setWindowTitle(QStringLiteral("修改运行配置"));
        setStyleSheet(ModernStyle::sheet());
        auto* root = ModernWidgets::page(this);
        root->addWidget(label(windowTitle(), "pageTitle", this));
        root->addWidget(label(QStringLiteral("系统  /  运行配置"), "muted", this));
        auto* scroll = new QScrollArea(this);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        auto* content = new QWidget;
        auto* cards = new QVBoxLayout(content);
        cards->setContentsMargins(0, 0, 0, 0);
        cards->setSpacing(12);
        auto panel = [&](const QString& title, const QString& hint) {
            auto* box = new QGroupBox(content);
            auto* v = ModernWidgets::panel(box);
            v->addWidget(label(title, "sectionTitle", box));
            auto* help = label(hint, "muted", box);
            help->setWordWrap(true);
            v->addWidget(help);
            auto* grid = new QGridLayout;
            grid->setHorizontalSpacing(12);
            grid->setVerticalSpacing(9);
            grid->setColumnStretch(1, 1);
            grid->setColumnStretch(3, 1);
            v->addLayout(grid);
            cards->addWidget(box);
            return grid;
        };
        auto field = [&](QGridLayout* grid, int row, int column, int id,
                         const QString& title, const QString& value) {
            auto* caption = new QLabel(title, content);
            auto* edit = new QLineEdit(value, content);
            edit->setObjectName(QString::fromLatin1(key(id)));
            edit->setToolTip(edit->objectName());
            edit->setAccessibleName(title);
            edit->setAlignment(Qt::AlignRight);
            edit->setMinimumWidth(86);
            edit->setMinimumHeight(28);
            caption->setBuddy(edit);
            grid->addWidget(caption, row, column);
            grid->addWidget(edit, row, column + 1);
            fields[id] = edit;
        };
        const auto& p = g_program_setInfor;
        auto* d = panel(QStringLiteral("录制与自动曝光"),
            QStringLiteral("录制范围向洞外延伸，自动曝光范围向洞内收缩。手动采集按点击里程和进洞提前量估算洞口。"));
        field(d, 0, 0, 0, QStringLiteral("进洞前开始录制（米）"), QString::number(p.rukouThreshold));
        field(d, 0, 2, 1, QStringLiteral("出洞后停止录制（米）"), QString::number(p.chukouThreshold));
        field(d, 1, 0, 2, QStringLiteral("进洞后开始调光（米）"), QString::number(p.AutoExposureEnterM));
        field(d, 1, 2, 3, QStringLiteral("出洞前停止调光（米）"), QString::number(p.AutoExposureExitM));
        field(d, 2, 0, 11, QStringLiteral("隧道合并距离（米）"), QString::number(p.TunnelMergeGapM));
        auto* mergeHelp = label(QStringLiteral("净间隔小于此值时连续录制，曝光仍逐洞调整。"), "muted", content);
        mergeHelp->setWordWrap(true);
        d->addWidget(mergeHelp, 2, 2, 1, 2);
        auto* gap = panel(QStringLiteral("防水盖与照明"),
            QStringLiteral("相邻隧道净间隔超过此值且时间充足时自动关闭。下次录制前提前开启。"));
        field(gap, 0, 0, 4, QStringLiteral("自动关闭间隔（米）"), QString::number(p.AutoCoverGapM));
        gap->addWidget(label(QStringLiteral("默认 10000 米（10 公里）"), "muted", content), 0, 2, 1, 2);
        const Limits l = Limits::from(g_cameraInfor[0]);
        bool same = true;
        for (int i = 1; i < p.CameraNumber; ++i) same = same && l == Limits::from(g_cameraInfor[i]);
        auto* cam = panel(QStringLiteral("相机参数范围 · 全部相机"),
            same ? QStringLiteral("保存后统一应用到所有相机。亮度为灰度值，可输入小数。") :
                   QStringLiteral("各相机范围不一致。这里显示第 1 台的范围，保存后所有相机将统一。"));
        field(cam, 0, 0, 5, QStringLiteral("最短曝光时间（μs）"), QString::number(l.exposureMin));
        field(cam, 0, 2, 6, QStringLiteral("最长曝光时间（μs）"), QString::number(l.exposureMax));
        field(cam, 1, 0, 7, QStringLiteral("最小增益"), QString::number(l.gainMin));
        field(cam, 1, 2, 8, QStringLiteral("最大增益"), QString::number(l.gainMax));
        field(cam, 2, 0, 9, QStringLiteral("自动亮度下限"), QString::number(l.brightnessMin, 'g', 15));
        field(cam, 2, 2, 10, QStringLiteral("自动亮度上限"), QString::number(l.brightnessMax, 'g', 15));
        cards->addStretch();
        scroll->setWidget(content);
        root->addWidget(scroll, 1);
        auto* footer = new QHBoxLayout;
        feedback = ModernWidgets::feedback(this);
        footer->addWidget(feedback, 1);
        auto* cancel = new QPushButton(QStringLiteral("取消"), this);
        auto* save = new QPushButton(QStringLiteral("保存并应用"), this);
        ModernWidgets::styleButton(cancel);
        ModernWidgets::styleButton(save);
        save->setProperty("variant", QStringLiteral("primary"));
        footer->addWidget(cancel);
        footer->addWidget(save);
        root->addLayout(footer);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(save, &QPushButton::clicked, this, [this] { saveChanges(); });
        showStoredValues(l);
        for (int i = 5; i <= 8; ++i)
            connect(fields[i], &QLineEdit::editingFinished, this, [this] {
                showStoredValues({fields[5]->text().toInt(), fields[6]->text().toInt(),
                                  fields[7]->text().toInt(), fields[8]->text().toInt(), 0.0, 0.0});
            });
        const QSize available = parent->screen()->availableGeometry().size();
        resize(qMin(850, available.width() - 40), qMin(710, available.height() - 60));
    }

    bool limitsChanged = false;

private:
    QLineEdit* fields[12] = {};
    QLabel* feedback = nullptr;
    static const char* key(int i) {
        static const char* const names[] = {"rukouThreshold","chukouThreshold","AutoExposureEnterM",
            "AutoExposureExitM","AutoCoverGapM","ExposureTimeMin","ExposureTimeMax","GainMin",
            "GainMax","AutoBrightnessMin","AutoBrightnessMax","TunnelMergeGapM"};
        return names[i];
    }

    void showStoredValues(const Limits& l) {
        TiXmlDocument doc(path().toLocal8Bit().constData());
        if (!doc.LoadFile() || !doc.RootElement()) return;
        auto* cameras = doc.RootElement()->FirstChildElement("camera_data");
        if (!cameras) return;
        int count = 0;
        for (auto* c = cameras->FirstChildElement(); c; c = c->NextSiblingElement()) {
            auto outside = [c](const char* keyName, int minimum, int maximum) {
                const auto* node = c->FirstChildElement(keyName);
                if (!node || !node->GetText()) return false;
                bool ok = false;
                const double value = QString::fromUtf8(node->GetText()).toDouble(&ok);
                return !ok || !(value >= minimum && value <= maximum);
            };
            if (outside("ExposureTime", l.exposureMin, l.exposureMax) ||
                outside("Gain", l.gainMin, l.gainMax)) ++count;
        }
        if (count)
            ModernStyle::setChip(feedback, QStringLiteral("%1 台相机的原曝光或增益超出当前范围。保存范围会保留原值，请在相机设置中核对。").arg(count), "warn");
        else
            ModernStyle::setChip(feedback, QStringLiteral("仅修改范围，保留各相机的曝光和增益设定值。"), "idle");
    }

    void invalid(int i, const QString& text) {
        ModernStyle::setChip(feedback, text, "error");
        fields[i]->setFocus();
        fields[i]->selectAll();
    }

    void saveChanges() {
        int v[9] = {};
        for (int i = 0; i < 9; ++i) {
            bool ok = false;
            v[i] = fields[i]->text().trimmed().toInt(&ok);
            if (!ok || (i < 5 && v[i] < 0))
                return invalid(i, i < 5 ? QStringLiteral("距离请输入非负整数。") : QStringLiteral("曝光时间和增益请输入整数。"));
        }
        bool ok1 = false, ok2 = false;
        const double lo = fields[9]->text().trimmed().toDouble(&ok1);
        const double hi = fields[10]->text().trimmed().toDouble(&ok2);
        const Limits limits{v[5],v[6],v[7],v[8],lo,hi};
        if (v[5] < 1 || v[5] > v[6]) return invalid(5, QStringLiteral("曝光时间须为正整数，最小值不能大于最大值。"));
        if (v[7] > v[8]) return invalid(7, QStringLiteral("最小增益不能大于最大增益。"));
        if (!ok1 || !ok2 || !limits.valid())
            return invalid(9, QStringLiteral("自动亮度范围为 1 至 254，上限至少比下限大 1。"));
        bool mergeOk = false;
        const int mergeM = fields[11]->text().trimmed().toInt(&mergeOk);
        if (!mergeOk || mergeM < 0) return invalid(11, QStringLiteral("隧道合并距离请输入非负整数。"));
        const QString error = persist(v, limits, mergeM);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("配置未保存"), error);
            return;
        }
        accept();
    }

    QString persist(const int* v, const Limits& limits, int mergeM) {
        std::lock_guard<std::mutex> guard(RuntimeConfig::mutex());
        TiXmlDocument doc(path().toLocal8Bit().constData());
        if (!doc.LoadFile() || !doc.RootElement()) return QStringLiteral("无法读取 Config.xml，请检查文件。");
        auto* program = doc.RootElement()->FirstChildElement("program_infor");
        auto* cameras = doc.RootElement()->FirstChildElement("camera_data");
        auto& p = g_program_setInfor;
        if (!program || !cameras) return QStringLiteral("配置缺少程序或相机节点。");
        auto* count = program->FirstChildElement("CameraNumber");
        if (!count || !count->GetText() || p.CameraNumber < 1 || p.CameraNumber > MAXCAMNUM ||
            QString::fromUtf8(count->GetText()).toInt() != p.CameraNumber)
            return QStringLiteral("相机数量无效或已在程序外修改，请核对文件并重启。");
        for (int i = 1; i <= p.CameraNumber; ++i) {
            const QString name = QStringLiteral("camera%1").arg(i, 2, 10, QChar('0'));
            if (!cameras->FirstChildElement(name.toLatin1().constData()))
                return QStringLiteral("缺少相机节点 %1，未写入任何修改。").arg(name);
        }
        for (int i = 0; i < 5; ++i)
            writeToXmlElement(program, key(i), QByteArray::number(v[i]).constData());
        writeToXmlElement(program, key(11), QByteArray::number(mergeM).constData());
        const QRegularExpression cameraName(QStringLiteral("^camera[0-9]+$"));
        for (auto* c = cameras->FirstChildElement(); c; c = c->NextSiblingElement()) {
            if (!cameraName.match(QString::fromUtf8(c->Value())).hasMatch()) continue;
            for (int i = 5; i < 9; ++i) writeToXmlElement(c, key(i), QByteArray::number(v[i]).constData());
            writeToXmlElement(c, key(9), QByteArray::number(limits.brightnessMin, 'g', 15).constData());
            writeToXmlElement(c, key(10), QByteArray::number(limits.brightnessMax, 'g', 15).constData());
        }
        if (!commitXml(doc)) return QStringLiteral("写入 Config.xml 失败，请检查磁盘空间和目录权限。");
        p.rukouThreshold = v[0];
        p.chukouThreshold = v[1];
        p.AutoExposureEnterM = v[2];
        p.AutoExposureExitM = v[3];
        p.AutoCoverGapM = v[4];
        p.TunnelMergeGapM = mergeM;
        for (int i = 0; i < p.CameraNumber; ++i) {
            if (!(limits == Limits::from(g_cameraInfor[i]))) limitsChanged = true;
            limits.apply(g_cameraInfor[i]);
        }
        return {};
    }
};
}
