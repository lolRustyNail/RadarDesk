// SPDX-License-Identifier: MIT
#include "ui/theme.h"
#include <QApplication>
#include <QDebug>
#include <QFontDatabase>
#include <QFontInfo>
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
            auto font = app.font();
            font.setPointSize(points);
            app.setFont(font);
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
                    qWarning().noquote() << "Missing glyphs:" << missing;
                }
                qInfo().noquote() << role << points << "pt / effective" << effective.pointSizeF()
                                  << "primary" << QFontInfo(effective).family() << "shaped:" << faces.join(',');
                ok &= shaped;
            }
        }
    }
    return ok ? 0 : 1;
}
