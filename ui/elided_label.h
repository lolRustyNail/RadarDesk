// SPDX-License-Identifier: MIT
#pragma once
#include <QEvent>
#include <QFontMetrics>
#include <QLabel>
#include <QResizeEvent>
#include <QSizePolicy>

namespace rd {
// Native QLabel text/layout, not a custom painter or QStyle. Keep the original
// text available to assistive technology and tooltips while showing explicit
// ellipsis rather than forcing the whole workbench to the longest title.
class ElidedLabel final : public QLabel {
public:
    explicit ElidedLabel(const QString &text, QWidget *parent = nullptr, int preferredLimit = 480)
        : QLabel(parent), preferredLimit_(preferredLimit) {
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        setMinimumWidth(0);
        setFullText(text);
    }
    void setFullText(const QString &text) {
        if (full_ == text) return;
        full_ = text;
        setToolTip(full_);
        setAccessibleName(full_);
        updateDisplay();
        updateGeometry();
    }
    const QString &fullText() const { return full_; }
    QSize sizeHint() const override {
        const auto h = QLabel::sizeHint().height();
        return QSize(qMin(preferredLimit_, fontMetrics().horizontalAdvance(full_) + 2 * margin() + 4), h);
    }
    QSize minimumSizeHint() const override { return QSize(0, QLabel::minimumSizeHint().height()); }
protected:
    void resizeEvent(QResizeEvent *event) override {
        QLabel::resizeEvent(event);
        updateDisplay();
    }
    void changeEvent(QEvent *event) override {
        QLabel::changeEvent(event);
        if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
            updateDisplay();
            updateGeometry();
        }
    }
private:
    void updateDisplay() {
        const int space = qMax(0, contentsRect().width() - 2 * margin());
        const QString shown = fontMetrics().elidedText(full_, Qt::ElideRight, space);
        if (QLabel::text() != shown) QLabel::setText(shown);
    }
    QString full_;
    const int preferredLimit_;
};
} // namespace rd
