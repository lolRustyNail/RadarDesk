// SPDX-License-Identifier: MIT
#include "ui/theme.h"
#include <QApplication>
#include <QDebug>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetricsF>
#include "app/font_render_probe.h"
#include <QLabel>

int main(int argc, char **argv) {
    QApplication app(argc,argv);
    const auto available = QFontDatabase::families(QFontDatabase::SimplifiedChinese);
    qInfo().noquote() << "QPA:" << app.platformName() << "Simplified Chinese families:" << available.join(',');
    bool ok = true;
    const QString strings = QStringLiteral("打开工程新建保存测量采集管理设备设置数据分析记录与回放书签删除串口曲线窗口自动吸附发送控制停止锁定接收报文通道时间戳过滤显示清空冻结暂停继续周期帧类型标准扩展错误计数总线负载连接断开速率校验返回检测更新源导航工作台菜单选项搜索有效字节信号导入配置统计确认缓存退出紧急 中文：，。／0123456789ABCDEFabcdef0x7FF");
    for (const auto appearance : {rd::theme::Appearance::Light, rd::theme::Appearance::Dark}) {
        rd::theme::apply(app, rd::theme::Density::Compact, appearance);
        for (const int points : {9, 10, 11}) {
            rd::theme::setInterfacePointSize(app,points);
            for (const auto &role : {QStringLiteral("body"), QStringLiteral("title"), QStringLiteral("mono")}) {
                QLabel label;
                rd::theme::setRole(&label, role);
                label.ensurePolished();
                const auto effective = label.font();
                QStringList faces;
                const bool shaped = rd::audit::fontCovers(strings, effective, faces);
                if (!shaped) {
                    QString missing;
                    for (QChar c : strings)
                        if (!missing.contains(c) && !rd::audit::fontCovers(QString(c), effective, faces)) missing += c;
                    QStringList codepoints;
                    for(const auto c:missing)
                        codepoints.append(QStringLiteral("U+%1").arg(c.unicode(),4,16,QLatin1Char('0')).toUpper());
                    qWarning().noquote() << "Missing glyphs:" << missing << codepoints.join(' ');
                }
                qInfo().noquote() << role << points << "pt / effective" << effective.pointSizeF()
                                  << "primary" << QFontInfo(effective).family() << "shaped:" << faces.join(',');
                if(role==QStringLiteral("mono")) {
                    QStringList han;
                    ok &= rd::audit::fontCovers(QStringLiteral("设备发送接收设置"),effective,han);
                    qInfo().noquote()<<"mono Han fallback:"<<han.join(',');
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
                    if(app.font().family().contains(QStringLiteral("CJK SC")))
                        for(const auto &face:han)
                            ok &= !face.endsWith(" JP") && !face.endsWith(" KR") && !face.endsWith(" TC");
#endif
                    const QFontMetricsF metrics(effective);
                    const auto zero=metrics.horizontalAdvance(QLatin1Char('0'));
                    for(const QChar digit:QStringLiteral("123456789ABCDEF"))
                        ok &= qAbs(metrics.horizontalAdvance(digit)-zero)<0.1;
                }
                ok &= shaped;
            }
        }
    }
    return ok ? 0 : 1;
}
