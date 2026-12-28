// SPDX-License-Identifier: MIT
#include "core/tx_draft_exchange.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>
#include <cmath>

namespace rd::txdraft {
namespace {
const QString Format = QStringLiteral("radardesk.tx-drafts");
bool fail(QString *error, const QString &reason) {
    if (error) *error = reason;
    return false;
}
QString rowError(int index, const QString &reason) {
    return QStringLiteral("第 %1 条：%2").arg(index + 1).arg(reason);
}
bool boundedInt(const QJsonValue &value, int min, int max, int *out) {
    if (!value.isDouble()) return false;
    const double number=value.toDouble();
    if (!std::isfinite(number) || std::floor(number)!=number || number<min || number>max)
        return false;
    *out=int(number);
    return true;
}
bool validName(const QString &name) {
    if (name.size()>120) return false;
    for (qsizetype i=0; i<name.size(); ++i) {
        const auto c=name.at(i);
        if (c.category()==QChar::Other_Control || c.category()==QChar::Other_Format)
            return false; // no invisible directional controls or multiline labels
        if (c.isHighSurrogate()) {
            if (++i>=name.size() || !name.at(i).isLowSurrogate()) return false;
        } else if (c.isLowSurrogate()) {
            return false;
        }
    }
    return true;
}
bool validate(const Record &r, QString *error) {
    if (!validName(r.name))
        return fail(error,QStringLiteral("名称过长或含控制字符"));
    if (r.channel!=QStringLiteral("CAN0") && r.channel!=QStringLiteral("CAN1"))
        return fail(error,QStringLiteral("通道必须为 CAN0 或 CAN1"));
    QString why;
    if (r.packet.esi || !validateCan(r.packet,&why))
        return fail(error,why.isEmpty()?QStringLiteral("不能交换 RX 专用状态"):why);
    if ((r.periodic && r.sequence) || r.interval<50 || r.interval>600000 ||
        r.offset<0 || r.offset>600000)
        return fail(error,QStringLiteral("触发模式或时间参数非法"));
    if ((r.dbc && r.dbcRevision.size()!=32) || (!r.dbc && !r.dbcRevision.isEmpty()))
        return fail(error,QStringLiteral("DBC 来源与 SHA-256 指纹不匹配"));
    return true;
}
bool unique(const QVector<Record> &rows, int index, QString *error) {
    for (int prior=0; prior<index; ++prior)
        if (sameRecord(rows[prior],rows[index]))
            return fail(error,rowError(index,QStringLiteral("与第 %1 条完全重复，未进行部分导入或导出").arg(prior+1)));
    return true;
}

// Qt's JSON object parser keeps the last duplicate member. Detect duplicate
// *decoded* keys in otherwise valid syntax before any field is interpreted.
// Strings are skipped with JSON escapes, including escaped key spellings.
bool uniqueKeys(const QByteArray &bytes) {
    struct Scope { bool object=false, expectsKey=false; QSet<QString> keys; };
    QVector<Scope> stack;
    for (qsizetype i=0; i<bytes.size(); ++i) {
        const char c=bytes.at(i);
        if (c=='{' || c=='[') {
            if (stack.size()>=4) return false;
            stack.append(Scope{c=='{',c=='{',{}});
        } else if (c=='}' || c==']') {
            if (stack.isEmpty()) return false;
            stack.removeLast();
        } else if (c==',') {
            if (!stack.isEmpty() && stack.last().object) stack.last().expectsKey=true;
        } else if (c=='"') {
            const qsizetype begin=i;
            do {
                ++i;
                if (i>=bytes.size()) return false;
                if (bytes.at(i)=='\\') {
                    ++i;
                    if (i>=bytes.size()) return false;
                    continue;
                }
                if (bytes.at(i)=='"') break;
            } while (i<bytes.size());
            if (i>=bytes.size()) return false;
            if (!stack.isEmpty() && stack.last().object && stack.last().expectsKey) {
                auto &scope=stack.last();
                const auto field=QJsonDocument::fromJson("["+bytes.mid(begin,i-begin+1)+"]").array();
                if (field.size()!=1 || !field.first().isString()) return false;
                const auto key=field.first().toString();
                if (scope.keys.contains(key)) return false;
                scope.keys.insert(key);
                scope.expectsKey=false;
            }
        }
    }
    return stack.isEmpty();
}
QJsonObject objectFor(const Record &r) {
    return {
        {"name",r.name},{"channel",r.channel},{"id",idText(r.packet)},
        {"extended",r.packet.extended},{"fd",r.packet.fd},{"brs",r.packet.brs},
        {"length",int(r.packet.data.size())},{"dlc",dlcForLen(r.packet.data.size())},
        {"hex",hexBytes(r.packet.data)},
        {"trigger",r.periodic?QStringLiteral("periodic"):r.sequence?QStringLiteral("sequence"):QStringLiteral("single")},
        {"intervalMs",r.interval},{"offsetMs",r.offset},
        {"source",r.dbc?QStringLiteral("DBC"):QStringLiteral("RAW")},
        {"dbcSha256",QString::fromLatin1(r.dbcRevision.toHex())}
    };
}
bool parseRecord(const QJsonObject &o, Record *out, QString *error) {
    if (o.size()!=14)
        return fail(error,QStringLiteral("缺少字段或存在未知字段"));
    for (const auto *key : {"name","channel","id","hex","trigger","source","dbcSha256"})
        if (!o.value(QLatin1String(key)).isString())
            return fail(error,QStringLiteral("字段 %1 必须为字符串").arg(QLatin1String(key)));
    for (const auto *key : {"extended","fd","brs"})
        if (!o.value(QLatin1String(key)).isBool())
            return fail(error,QStringLiteral("字段 %1 必须为布尔值").arg(QLatin1String(key)));
    Record r;
    r.name=o.value("name").toString();
    r.channel=o.value("channel").toString();
    r.packet.extended=o.value("extended").toBool();
    r.packet.fd=o.value("fd").toBool();
    r.packet.brs=o.value("brs").toBool();
    const QString id=o.value("id").toString();
    static const QRegularExpression stdId(QStringLiteral("\\A0x[0-9A-Fa-f]{3}\\z"));
    static const QRegularExpression extId(QStringLiteral("\\A0x[0-9A-Fa-f]{8}\\z"));
    bool idOk=false;
    r.packet.id=id.mid(2).toUInt(&idOk,16);
    if (!idOk || !(r.packet.extended?extId:stdId).match(id).hasMatch())
        return fail(error,QStringLiteral("CAN ID 与 IDE 格式不匹配"));
    const QString hex=o.value("hex").toString();
    static const QRegularExpression hexShape(QStringLiteral("\\A[0-9A-Fa-f]{2}(?: [0-9A-Fa-f]{2}){0,63}\\z"));
    if (!hex.isEmpty() && (hex.size()>191 || !hexShape.match(hex).hasMatch()))
        return fail(error,QStringLiteral("HEX 必须为 0 至 64 个完整字节，以单个空格分隔"));
    r.packet.data=QByteArray::fromHex(hex.toLatin1());
    int length=0,dlc=0;
    if (!boundedInt(o.value("length"),0,64,&length) || !boundedInt(o.value("dlc"),0,15,&dlc) ||
        length!=r.packet.data.size() || dlc!=dlcForLen(length))
        return fail(error,QStringLiteral("长度、DLC 和 HEX 字节不一致"));
    const QString trigger=o.value("trigger").toString();
    if (trigger==QStringLiteral("periodic")) r.periodic=true;
    else if (trigger==QStringLiteral("sequence")) r.sequence=true;
    else if (trigger!=QStringLiteral("single"))
        return fail(error,QStringLiteral("不支持的触发模式"));
    if (!boundedInt(o.value("intervalMs"),50,600000,&r.interval) ||
        !boundedInt(o.value("offsetMs"),0,600000,&r.offset))
        return fail(error,QStringLiteral("周期或序列偏移非法"));
    const QString source=o.value("source").toString();
    const QString sha=o.value("dbcSha256").toString();
    if (source==QStringLiteral("DBC")) {
        static const QRegularExpression digest(QStringLiteral("\\A[0-9A-Fa-f]{64}\\z"));
        if (sha.size()!=64 || !digest.match(sha).hasMatch())
            return fail(error,QStringLiteral("DBC 需要完整 SHA-256 指纹"));
        r.dbc=true;r.dbcRevision=QByteArray::fromHex(sha.toLatin1());
    } else if (source!=QStringLiteral("RAW") || !sha.isEmpty()) {
        return fail(error,QStringLiteral("来源类型或指纹不匹配"));
    }
    if (!validate(r,error)) return false;
    *out=std::move(r);
    return true;
}
} // namespace
QString idText(const CanPacket &p) {
    return QStringLiteral("0x")+QStringLiteral("%1").arg(p.id,p.extended?8:3,16,QLatin1Char('0')).toUpper();
}
bool sameRecord(const Record &a,const Record &b) {
    return a.name==b.name && a.channel==b.channel && a.packet.id==b.packet.id &&
        a.packet.fd==b.packet.fd && a.packet.extended==b.packet.extended && a.packet.brs==b.packet.brs &&
        a.packet.esi==b.packet.esi && a.packet.data==b.packet.data &&
        a.periodic==b.periodic && a.sequence==b.sequence && a.interval==b.interval &&
        a.offset==b.offset && a.dbc==b.dbc && a.dbcRevision==b.dbcRevision;
}
bool encode(const QVector<Record> &rows,QByteArray *out,QString *error) {
    if (error) error->clear();
    if (!out) return fail(error,QStringLiteral("缺少输出缓冲区"));
    out->clear();
    if (rows.isEmpty() || rows.size()>MaxRows)
        return fail(error,QStringLiteral("草稿文件须包含 1 至 64 条记录"));
    QJsonArray items;
    for (int i=0;i<rows.size();++i) {
        QString why;
        if (!validate(rows[i],&why)) return fail(error,rowError(i,why));
        if (!unique(rows,i,error)) return false;
        items.append(objectFor(rows[i]));
    }
    const auto bytes=QJsonDocument(QJsonObject{{"format",Format},{"schema",1},{"drafts",items}})
        .toJson(QJsonDocument::Indented);
    if (bytes.size()>MaxBytes)
        return fail(error,QStringLiteral("草稿文件超过 64 KiB，请分批导出"));
    *out=bytes;
    return true;
}
bool decode(const QByteArray &bytes,QVector<Record> *out,QString *error) {
    if (error) error->clear();
    if (!out) return fail(error,QStringLiteral("缺少输出缓冲区"));
    out->clear();
    if (bytes.isEmpty() || bytes.size()>MaxBytes)
        return fail(error,QStringLiteral("草稿文件为空或超过 64 KiB"));
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString decoded=decoder.decode(bytes); // force evaluation of Qt's lazy decode proxy
    Q_UNUSED(decoded);
    if (decoder.hasError())
        return fail(error,QStringLiteral("草稿文件必须是有效 UTF-8"));
    QJsonParseError pe;
    const auto doc=QJsonDocument::fromJson(bytes,&pe);
    if (pe.error!=QJsonParseError::NoError || !doc.isObject())
        return fail(error,QStringLiteral("草稿文件不是有效 JSON"));
    if (!uniqueKeys(bytes))
        return fail(error,QStringLiteral("JSON 存在重复字段或结构过深"));
    const auto root=doc.object();
    int schema=0;
    if (root.size()!=3 || !root.value("format").isString() || root.value("format").toString()!=Format ||
        !boundedInt(root.value("schema"),1,1,&schema) || !root.value("drafts").isArray())
        return fail(error,QStringLiteral("不支持的 RadarDesk 草稿格式或版本"));
    const auto rows=root.value("drafts").toArray();
    if (rows.isEmpty() || rows.size()>MaxRows)
        return fail(error,QStringLiteral("草稿文件须包含 1 至 64 条记录"));
    QVector<Record> complete;
    complete.reserve(rows.size());
    for (int i=0;i<rows.size();++i) {
        if (!rows[i].isObject()) return fail(error,rowError(i,QStringLiteral("记录必须为对象")));
        Record r;
        QString why;
        if (!parseRecord(rows[i].toObject(),&r,&why)) return fail(error,rowError(i,why));
        complete.append(std::move(r));
        if (!unique(complete,i,error)) return false;
    }
    *out=std::move(complete);
    return true;
}
} // namespace rd::txdraft
