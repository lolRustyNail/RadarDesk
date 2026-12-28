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
        "BO_ 1283 WideScaled: 8 Demo\n SG_ Value : 7|53@0+ (0.01,0) [-1e308|1e308] \"\" Demo\n"
        "BO_ 1284 AliasedValue: 1 Demo\n SG_ Value : 0|8@1+ (1,1e18) [-1e308|1e308] \"\" Demo\n"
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
    // Combine the numeric codec's exact forward/ambiguity checks with the saved TX editor.
    const qint64 sourceCode=3975583000960973LL;
    quint64 packed=quint64(sourceCode)<<11;
    QByteArray scaledBytes(8,'\0');
    for(int i=7;i>=0;--i){scaledBytes[i]=char(packed&0xff);packed>>=8;}
    const auto *db=panel.databaseForChannel("CAN0");
    const auto *scaled=db?db->find(0x503,false):nullptr;
    QMap<QString,double> values; QMap<QString,qint64> raw;
    if(!check(scaled && db->decode(*scaled,scaledBytes,&values,&error,&raw) && raw.value("Value")==sourceCode &&
              panel.prepareDbcDraft("CAN0",0x503,false,false,false,values,"scaled exact",&error) && save->isEnabled(),
              "numeric codec resolves the unique 53-bit scaled Motorola value in the real DBC TX editor"))return 1;
    save->click();
    const int scaledRow=rows->rowCount()-1;
    const auto stored=row(scaledRow);
    open(scaledRow);name->setText("scaled rename");save->click();
    const auto afterScaled=row(scaledRow);
    check(stored["data"].toString().remove(' ')==QString::fromLatin1(scaledBytes.toHex()).toUpper() &&
          afterScaled["data"]==stored["data"] && afterScaled["dbcDraft"].toBool() &&
          afterScaled["dbcRevision"]==stored["dbcRevision"],
          "scaled-value editing keeps exact Motorola bytes, DBC fingerprint and source");
    auto ambiguous=stored;
    ambiguous["id"]="0x504";ambiguous["data"]="01";ambiguous["name"]="ambiguous source";
    auto cfg=panel.config();auto savedJobs=cfg["jobs"].toArray();savedJobs.append(ambiguous);cfg["jobs"]=savedJobs;
    panel.applyConfig(cfg);hub.setExternalCanTxAuthorized(true); // fake backend only
    const int ambiguousRow=rows->rowCount()-1;open(ambiguousRow);
    check(hex->text()=="01" && !mode->isEnabled() && !save->isEnabled() && !send->isEnabled() &&
          status->text().contains(QStringLiteral("只读")),
          "an engineering value that conflates raw codes remains the original read-only DBC snapshot");
    save->click();send->click();
    check(row(ambiguousRow)==ambiguous && handoffs==0 && !hub.health().txDepth,
          "the ambiguous DBC snapshot cannot be saved as changed RAW or reach the fake backend");
    return failures ? 1 : 0;
}
