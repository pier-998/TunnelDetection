#pragma once
#include <QString>
#include <QRegularExpression>

// Display identity only; never use this value as an array or relay index.
namespace CameraUiHelper {
inline QString displayName(const QString &configuredName)
{
    const QString name = configuredName.trimmed();
    const auto match = QRegularExpression(QStringLiteral("^([0-9]+)Cam"),
        QRegularExpression::CaseInsensitiveOption).match(name);
    if (match.hasMatch()) {
        bool ok = false;
        const int number = match.captured(1).toInt(&ok);
        if (ok && number > 0)
            return QStringLiteral("相机 %1").arg(number, 2, 10, QLatin1Char('0'));
    }
    return name.isEmpty() ? QStringLiteral("相机（未命名）")
                          : QStringLiteral("相机 %1").arg(name);
}
}

