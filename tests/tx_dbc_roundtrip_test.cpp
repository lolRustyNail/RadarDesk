// SPDX-License-Identifier: MIT
#include "ui/tx_panel.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <cstdio>

using namespace rd;

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    int failures = 0;
    auto check = [&](bool ok, const char *description) {
        std::fprintf(stderr, "%s %s\n", ok ? "PASS" : "FAIL", description);
        if (!ok) ++failures;
        return ok;
    };
    QTemporaryDir temp;
    QFile fixture(temp.filePath("synthetic-precision.dbc"));
    if (!check(fixture.open(QIODevice::WriteOnly), "create synthetic DBC")) return 1;
    fixture.write("VERSION \"Synthetic\"\nBU_: Demo\n"
        "BO_ 1281 Wide: 8 Demo\n SG_ Reading : 0|53@1+ (1,0) [0|9007199254740991] \"\" Demo\n"
        "BO_ 1282 TinyEnum: 1 Demo\n SG_ State : 0|2@1+ (0.000000001,0) [0|0.000000004] \"\" Demo\n"
        "VAL_ 1282 State 0 \"A\" 1 \"B\" 2 \"C\" 3 \"D\" ;\n");
    fixture.close();
    EventHub hub;
    hub.setMockAllowed(false);
    QString error;
    if (!check(hub.beginExternalCan({"CAN0"}, true, &error), "open only an in-process fake adapter")) return 1;
    int handoffs = 0;
    QObject::connect(&hub, &EventHub::physicalCanTxRequested, &hub,
                     [&](quint64, const QString &, const CanPacket &) { ++handoffs; });
    TxPanel panel(&hub);
    panel.setWorkspaceBinding("CAN0", true, hub.externalCanGeneration());
    if (!check(panel.loadDbc("CAN0", fixture.fileName(), &error), "map synthetic definitions")) return 1;
    auto *save = panel.findChild<QPushButton *>("txAddJob");
    auto *edit = panel.findChild<QPushButton *>("txEditSelected");
    auto *erase = panel.findChild<QPushButton *>("txDeleteSelected");
    auto *cancel = panel.findChild<QPushButton *>("txCancelEdit");
    auto *send = panel.findChild<QPushButton *>("txSendOnce");
    auto *rows = panel.findChild<QTableWidget *>("txJobs");
    auto *mode = panel.findChild<QComboBox *>("txMode");
    auto *name = panel.findChild<QLineEdit *>("txJobName");
    auto *hex = panel.findChild<QLineEdit *>("txRawHex");
    auto *status = panel.findChild<QLabel *>("txNotice");
    auto row = [&](int r) { return panel.config()["jobs"].toArray().at(r).toObject(); };
    auto open = [&](int r) { rows->setCurrentCell(r,0); edit->click(); };
    if (!check(panel.prepareDbcDraft("CAN0", 0x501, false, false, false, {{"Reading",9007199254740991.0}},
                                    "wide", &error), "wide count can be prepared exactly")) return 1;
    save->click();
    if (!check(panel.prepareDbcDraft("CAN0", 0x502, false, false, false, {{"State",2e-9}},
                                    "tiny", &error), "adjacent enum codes map to distinct physical values")) return 1;
    save->click();
    if (!check(rows->rowCount()==2, "persist two explicit test drafts")) return 1;
    const auto original = panel.config();
    for (int i=0; i<2; ++i) {
        const auto before = row(i);
        open(i);
        check(mode->currentIndex()==0 && !mode->isEnabled(), "saved DBC row stays in the DBC editor");
        if (i==0) {
            const auto *field=qobject_cast<QLineEdit *>(panel.findChild<QTableWidget *>("txSignals")->cellWidget(0,1));
            check(field && field->text()=="9007199254740991", "editor preserves every digit of the 53-bit raw value");
        } else {
            const auto *field=qobject_cast<QComboBox *>(panel.findChild<QTableWidget *>("txSignals")->cellWidget(0,1));
            check(field && field->currentText()=="C", "editor selects the exact enum code, not the nearest physical value");
        }
        name->setText(QStringLiteral("renamed %1").arg(i)); save->click();
        auto after=row(i); after["name"]=before["name"];
        check(row(i)["name"].toString()==QStringLiteral("renamed %1").arg(i) && before==after &&
              after["dbcDraft"].toBool(), "rename preserves every persisted field and the DBC fingerprint");
    }

    auto replaceSecond = [&](QJsonObject item) {
        auto cfg=original; auto jobs=cfg["jobs"].toArray(); jobs.replace(1,item); cfg["jobs"]=jobs;
        panel.applyConfig(cfg);
        hub.setExternalCanTxAuthorized(true); // fake only, to exercise the data validation independently of the session gate
        open(1);
    };
    auto incompatible=original["jobs"].toArray().at(1).toObject();
    incompatible["data"]="FE"; // Signal occupies only the two low bits, other bits may not silently disappear.
    replaceSecond(incompatible);
    check(hex->text()=="FE" && !hex->isEnabled() && !mode->isEnabled() && !save->isEnabled() && !send->isEnabled() &&
          status->text().contains(QStringLiteral("只读")), "non-reproducible frame remains visible but read-only");
    save->click(); send->click();
    check(row(1)==incompatible && handoffs==0 && hub.health().txDepth==0,
          "unrepresentable bytes cannot be changed, sent, or converted to RAW by saving");
    cancel->click();
    check(hex->text().isEmpty() && !send->isEnabled(), "cancel leaves no sendable previous snapshot");
    open(1); erase->click();
    check(rows->rowCount()==1 && hex->text().isEmpty() && !send->isEnabled(),
          "deleting an invalid row cannot promote its former snapshot to an unsaved raw draft");

    auto stale=original["jobs"].toArray().at(1).toObject();
    stale["dbcRevision"]=QString(64,QLatin1Char('0'));
    replaceSecond(stale);
    check(mode->currentIndex()==0 && save->isEnabled() && save->text().contains(QStringLiteral("复核")) &&
          !send->isEnabled(), "changed revision requires explicit review before single send");
    send->click();
    check(handoffs==0 && hub.health().txDepth==0, "blocked review cannot queue a frame");
    save->click();
    check(row(1)["dbcDraft"].toBool() && row(1)["dbcRevision"]==original["jobs"].toArray().at(1).toObject()["dbcRevision"] &&
          row(1)["data"]==stale["data"], "explicit review retains DBC lineage and exact bytes");
    replaceSecond(incompatible);
    check(panel.loadDbc("CAN0",fixture.fileName(),&error), "reimport same local fixture");
    hub.setExternalCanTxAuthorized(true);
    check(hex->text().isEmpty() && !send->isEnabled() && handoffs==0,
          "replacing mapping clears an unresolved preview instead of making it a valid raw draft");
    return failures ? 1 : 0;
}
