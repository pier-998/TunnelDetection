#pragma once
#include "ModernStyle.h"
#include <QFrame>
#include <QGroupBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSizePolicy>
#include <QVariant>
#include <QBuffer>
#include <QPainter>
#include <QImage>

namespace ModernWidgets {
inline void role(QWidget *w, const char *value) {
    w->setProperty("uiRole", QString::fromLatin1(value));
    w->style()->unpolish(w); w->style()->polish(w);
}
inline QLabel *label(const QString &text, const char *kind, QWidget *parent) {
    auto *l = new QLabel(text, parent); role(l, kind); return l;
}
inline void styleButton(QPushButton *b, bool soft = false) {
    b->setProperty("variant", QString::fromLatin1(soft ? "soft" : "outline"));
    b->setMinimumHeight(34); b->setAutoDefault(false);
    b->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    b->style()->unpolish(b); b->style()->polish(b);
}
// -1: unknown/mixed; 0: off; 1: on. No signals or hardware commands.
inline void setPairSelection(QPushButton *on, QPushButton *off, int state) {
    for (auto *b : {on, off}) {
        if (!b) continue;
        b->setProperty("variant", QStringLiteral("choice"));
        b->setProperty("selected", state == (b == on ? 1 : 0));
        b->style()->unpolish(b); b->style()->polish(b); b->update();
    }
}
inline void stylePair(QPushButton *on, QPushButton *off) {
    styleButton(on); styleButton(off); setPairSelection(on, off, -1);
}
inline QVBoxLayout *page(QWidget *w) {
    auto *v = new QVBoxLayout(w); v->setContentsMargins(22,20,22,18); v->setSpacing(14); return v;
}
inline QVBoxLayout *panel(QGroupBox *box) {
    role(box, "panel"); box->setTitle(QString());
    auto *v = new QVBoxLayout(box); v->setContentsMargins(16,14,16,16); v->setSpacing(10); return v;
}
inline QFrame *tile(QWidget *parent) {
    auto *f = new QFrame(parent); role(f, "tile"); return f;
}
inline QLabel *chip(QWidget *parent) {
    auto *l = label(QString(), "chip", parent); l->setAlignment(Qt::AlignCenter); return l;
}
// Compact status chip: draw the bulb without external resources or emoji fonts.
inline void lightChip(QLabel *l, bool on) {
    if (!l) return;
    QImage img(16, 16, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img); p.setRenderHint(QPainter::Antialiasing);
    const QColor ink(on ? "#15803D" : "#64748B");
    p.setPen(QPen(ink, 1.25, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(on ? QBrush(ink) : QBrush(Qt::NoBrush));
    p.drawEllipse(QRectF(4.5, 3.5, 7, 7));
    p.drawLine(QPointF(6.5, 11), QPointF(9.5, 11));
    p.drawLine(QPointF(7, 13), QPointF(9, 13));
    if (on) {
        p.drawLine(8, 0, 8, 2); p.drawLine(1, 7, 3, 7);
        p.drawLine(13, 7, 15, 7); p.drawLine(2, 2, 3, 3);
        p.drawLine(13, 2, 12, 3);
    }
    p.end();
    // QLabel rich text supports data URLs via QTextDocument; use a painted
    // symbol in a separate inline image, keeping the original chip styling.
    QByteArray bytes; QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly);
    img.save(&buffer, "PNG");
    l->setTextFormat(Qt::AutoText);
    ModernStyle::setChip(l, QStringLiteral("<img width='16' height='16' src='data:image/png;base64,%1'/> %2")
        .arg(QString::fromLatin1(bytes.toBase64()), on ? QStringLiteral("已开启") : QStringLiteral("已关闭")), on ? "ok" : "idle");
}
inline QLabel *feedback(QWidget *parent) {
    auto *l = label(QString(), "feedback", parent); l->setWordWrap(true); return l;
}
} // namespace ModernWidgets
