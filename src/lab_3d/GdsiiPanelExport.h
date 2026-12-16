#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>
#include <QVariantMap>

namespace lab3d {

// One local panel result. Remote analyses have their own read-only path and
// cannot replace this snapshot, supply bytes, or choose a save destination.
class GdsiiPanelExport final {
public:
    QVariantMap analyze(const QString& cellName);
    QVariantMap saveNew(const QString& revision, const QString& format, const QUrl& selectedFile) const;

private:
    QString m_revision;
    QByteArray m_stream;
    QByteArray m_svg;
};

} // namespace lab3d
