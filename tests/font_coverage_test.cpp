// SPDX-License-Identifier: MIT
#include "ui/theme.h"
#include "tests/font_ui_corpus.h"
#include <QElapsedTimer>
#include <QSet>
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
    // Verify extraction as well as shaping: comment/doc glyphs aren't required,
    // and named raw strings, adjacent literals and Unicode escapes remain visible.
    const QString fixture = QString::fromUtf8(R"TEST(// "幽"
        /* QStringLiteral("噪") */ auto first = 1'000 + u8"界" "面";
        auto raw = R"cap(信//号 "字")cap"; auto c = U'形';
        auto escaped = "\u8bbe\U00005907"; auto ascii = "\\u9B3C";
    )TEST");
    rd::audit::UiCorpus sample;
    rd::audit::addUiLiterals(sample, fixture, "fixture");
    rd::audit::addUiLiterals(sample, QStringLiteral("// continued ") + QLatin1Char('\\') +
                                       QStringLiteral("\n\"幻\""), "fixture");
    const QString expected = QStringLiteral("界面信号字形设备");
    bool ok = rd::audit::uiTokens().isValid() && sample.firstFile.size() == expected.size();
    for (const auto cp : expected.toUcs4())
        ok &= sample.firstFile.contains(cp);
    if (!ok) {
        qCritical() << "UI literal scanner self-check failed:" << sample.text();
        return 1;
    }
    QElapsedTimer timer;
    timer.start();
    const auto corpus = rd::audit::productionUiCorpus(QDir(QString::fromUtf8(RD_FONT_TEST_SOURCE_DIR)));
    int han = 0;
    for (const char32_t cp : corpus.firstFile.keys())
        han += QChar::script(cp) == QChar::Script_Han;
    if (!corpus.error.isEmpty() || corpus.files == 0 || han == 0) {
        qCritical() << "UI source corpus unavailable:" << corpus.error;
        return 1;
    }
    qInfo() << "UI literal corpus:" << corpus.files << "production source files," << han
            << "distinct Han characters," << corpus.firstFile.size() << "printable non-ASCII code points;"
            << "scan ms:" << timer.elapsed();
    const QString seed = QStringLiteral("打开工程新建保存测量采集管理设备设置数据分析记录与回放书签删除串口曲线窗口自动吸附发送控制停止锁定接收报文通道时间戳过滤显示清空冻结暂停继续周期帧类型标准扩展错误计数总线负载连接断开速率校验返回检测更新源导航工作台菜单选项搜索有效字节信号导入配置统计确认缓存退出紧急 中文：，。／0123456789ABCDEFabcdef0x7FF");
    const QString strings = seed + QLatin1Char(' ') + corpus.text();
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
                    QSet<char32_t> reported;
                    for (const auto value : strings.toUcs4()) {
                        const char32_t cp = value;
                        const auto probe = QString::fromUcs4(&cp, 1);
                        if (!reported.contains(cp) && !rd::audit::fontCovers(probe, effective, faces)) {
                            qWarning().noquote() << "Missing glyph:" << QStringLiteral("U+%1").arg(cp, 4, 16, QLatin1Char('0')).toUpper()
                                                 << probe << corpus.firstFile.value(cp, "representative UI sample");
                            reported.insert(cp);
                        }
                    }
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
