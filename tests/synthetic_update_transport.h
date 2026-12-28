// SPDX-License-Identifier: MIT
#pragma once
#include "app/update_dialog.h"
#include <QCryptographicHash>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

namespace rd::audit {
class SyntheticUpdateTransport final : public updates::Transport {
  public:
    QByteArray payload = "synthetic save/update audit only; not executable";
    updates::Release release;
    QByteArray manifestBytes;
    int downloads = 0;
    QString stagedPath;
    SyntheticUpdateTransport() {
        using namespace updates;
        const auto digest = [](const QByteArray &value) {
            return QString::fromLatin1(QCryptographicHash::hash(value, QCryptographicHash::Sha256).toHex());
        };
        const auto v = *version("99.0.0-preview");
        const Asset installer{setupName(v), assetUrl(v, setupName(v)), payload.size(), digest(payload)};
        manifestBytes = QJsonDocument(QJsonObject{{"schema",1},{"productVersion",v.text},{"tag","v"+v.text},
            {"platform","windows"},{"architecture","x64"},{"asset",installer.name},
            {"size",double(installer.size)},{"sha256",installer.hash}}).toJson(QJsonDocument::Compact);
        release = {v, "v"+v.text, "Offline synthetic fixture", installer,
                    {manifestName(v),assetUrl(v,manifestName(v)),manifestBytes.size(),digest(manifestBytes)}};
    }
    bool busy() const override { return false; }
    void metadata(const QString &, Checked cb) override { cb({true,release,{},{}}); }
    void manifest(const updates::Release &, Done cb) override { cb(true,manifestBytes,{}); }
    void installer(const updates::Release &r,const QString &path,Done cb,Progress progress={}) override {
        ++downloads;stagedPath=path;
        QFile file(path);
        if(!updates::bytesMatch(payload,r.installer)||!file.open(QIODevice::WriteOnly|QIODevice::NewOnly)||
           file.write(payload)!=payload.size()||!file.flush()){cb(false,{},"fixture write failed");return;}
        file.close();if(progress)progress(payload.size(),payload.size());cb(true,{},{});
    }
    void cancel(const QString &) override {}
};
} // namespace rd::audit
