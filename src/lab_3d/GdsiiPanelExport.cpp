#include "GdsiiPanelExport.h"
#include "physics/multidomain_engines.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUuid>

namespace lab3d {
namespace {
QVariantMap failure(const QString& message) {
    return {{"ok", false}, {"error", message}};
}
} // namespace

QVariantMap GdsiiPanelExport::analyze(const QString& cellName) {
    m_revision.clear();
    m_stream.clear();
    m_svg.clear();
    const auto masks = lab::physics::generateAndVerifyGdsii(cellName.toStdString());
    const auto json = QByteArray::fromStdString(lab::physics::gdsiiResultToJson(masks));
    auto report = QJsonDocument::fromJson(json).object().toVariantMap();
    if (!masks.ok) return report;
    if (!report.value("ok").toBool() || masks.gdsBytes.empty() || masks.parsedRects.empty())
        return failure("El análisis no produjo una geometría exportable.");

    // The stream and view come from this exact run, never from QML input or
    // from a second run after the save dialog has opened.
    m_stream = QByteArray(reinterpret_cast<const char*>(masks.gdsBytes.data()),
                           static_cast<qsizetype>(masks.gdsBytes.size()));
    m_svg = QByteArray::fromStdString(
        lab::physics::renderGdsiiRectsToSvg(masks.cellName, masks.parsedRects, 960, 640));
    if (m_svg.isEmpty()) return failure("No se pudo representar la máscara.");
    m_revision = QUuid::createUuid().toString(QUuid::WithoutBraces);
    report.insert("exportRevision", m_revision);
    report.insert("maskPreview", "data:image/svg+xml;base64," + QString::fromLatin1(m_svg.toBase64()));
    return report;
}

QVariantMap GdsiiPanelExport::saveNew(const QString& revision, const QString& format,
                                      const QUrl& selectedFile) const {
    if (m_revision.isEmpty() || revision != m_revision)
        return failure("El resultado cambió. Vuelva a ejecutar el análisis.");
    if (format != "gds" && format != "svg")
        return failure("Seleccione GDSII o SVG.");
    if (!selectedFile.isValid() || !selectedFile.isLocalFile() || !selectedFile.authority().isEmpty()
        || selectedFile.hasQuery() || selectedFile.hasFragment())
        return failure("Seleccione un archivo local.");

    const auto path = QDir::fromNativeSeparators(selectedFile.toLocalFile());
    if (!QDir::isAbsolutePath(path) || path.startsWith("//") || path.contains(QChar::Null))
        return failure("La ruta debe ser local y absoluta.");
#ifdef Q_OS_WIN
    // No UNC, device namespace or alternate data streams on Windows.
    if (path.size() < 4 || !path[0].isLetter() || path[1] != ':' || path[2] != '/'
        || path.indexOf(':', 2) != -1)
        return failure("Seleccione un archivo local en una unidad de disco.");
    static const QRegularExpression deviceName(
        R"((?:^|/)(?:CON|AUX|NUL|PRN|COM[1-9]|LPT[1-9])(?:[ .]|/|$))",
        QRegularExpression::CaseInsensitiveOption);
    if (deviceName.match(path).hasMatch())
        return failure("Ese nombre está reservado por el sistema.");
#endif
    const QFileInfo info(path);
    if (info.suffix().compare(format, Qt::CaseInsensitive) != 0)
        return failure("La extensión debe ser ." + format + ".");
    if (!info.dir().exists())
        return failure("La carpeta de destino no existe.");

    const QByteArray& bytes = format == "gds" ? m_stream : m_svg;
    QFile output(path);
    // NewOnly is enforced by the OS at creation, unlike exists()+WriteOnly.
    // Never fall back to truncation, even if a different writer just won.
    if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return failure("No se pudo crear el archivo. Elija un nombre nuevo en una carpeta con permiso de escritura.");
    const auto nativePath = QDir::toNativeSeparators(info.absoluteFilePath());
    const bool written = output.write(bytes) == bytes.size() && output.flush();
    output.close();
    if (!written || output.error() != QFileDevice::NoError)
        return failure("Escritura incompleta. Revise el archivo nuevo: " + nativePath);
    return {{"ok", true}, {"path", nativePath}, {"bytes", static_cast<qlonglong>(bytes.size())}};
}

} // namespace lab3d
