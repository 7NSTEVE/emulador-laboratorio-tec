#include "lab_3d/GdsiiPanelExport.h"
#include "physics/multidomain_engines.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QUrl>

#include <algorithm>
#include <array>
#include <barrier>
#include <iostream>
#include <thread>

namespace {
QByteArray readAll(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
}

QByteArray streamBytes(const lab::physics::GdsiiResult& result) {
    return QByteArray(reinterpret_cast<const char*>(result.gdsBytes.data()),
                      static_cast<qsizetype>(result.gdsBytes.size()));
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    int passed = 0, failed = 0;
    auto check = [&](bool ok, const char* what) {
        if (ok) ++passed;
        else { ++failed; std::cerr << "[FAIL] " << what << '\n'; }
    };
    QTemporaryDir dir;
    if (!dir.isValid()) { std::cerr << "[FAIL] temporary directory\n"; return 1; }
    const auto file = [&](const QString& name) { return QUrl::fromLocalFile(dir.filePath(name)); };
    const auto binary = file(QStringLiteral("diseño con espacios.gds"));
    const auto view = file(QStringLiteral("diseño con espacios.svg"));
    lab3d::GdsiiPanelExport panel;
    check(!panel.saveNew({}, "gds", binary).value("ok").toBool(), "no snapshot");
    const auto report = panel.analyze("INV_TEC_TEST");
    const auto ticket = report.value("exportRevision").toString();
    check(report.value("ok").toBool() && !ticket.isEmpty(), "valid snapshot");
    check(report.value("parsedBoundaryCount").toInt() == 11 &&
          report.value("drcClean").toBool() && report.value("lvsMatched").toBool(), "layout analysis");
    auto rejected = [&](const QUrl& url, const QString& fmt = "gds") {
        const auto res = panel.saveNew(ticket, fmt, url);
        return !res.value("ok").toBool() && !res.value("error").toString().isEmpty();
    };
    check(rejected({}), "empty URL");
    check(rejected(QUrl("https://example.invalid/inv.gds")), "remote URL");
    check(rejected(QUrl("file://server/share/inv.gds")), "UNC");
    check(rejected(QUrl("file:relative.gds")), "relative");
    check(rejected(file("missing/inv.gds")), "missing directory");
    check(rejected(view), "wrong extension");
    check(rejected(file("x.other"), "other"), "unsupported file type");
    auto withExtra = binary;
    withExtra.setQuery("q");
    check(rejected(withExtra), "URL query");
    withExtra = binary;
    withExtra.setFragment("a");
    check(rejected(withExtra), "URL fragment");
#ifdef Q_OS_WIN
    check(rejected(file("NUL.gds")), "device name");
    check(rejected(file("inv.gds:another.gds")), "alternate stream");
#endif
    check(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).isEmpty(), "nothing created on rejection");

    const auto expected = lab::physics::generateAndVerifyGdsii("INV_TEC_TEST");
    const auto bytes = streamBytes(expected);
    const auto svg = QByteArray::fromStdString(
        lab::physics::renderGdsiiRectsToSvg(expected.cellName, expected.parsedRects, 960, 640));
    check(report.value("maskPreview").toString() ==
          "data:image/svg+xml;base64," + QString::fromLatin1(svg.toBase64()), "preview matches geometry");
    // Read-only analyses share no mutable state with the user's pending save.
    check(lab::physics::generateAndVerifyGdsii("OTHER_CELL").ok, "independent read-only analysis");
    const auto wrote = panel.saveNew(ticket, "gds", binary);
    check(wrote.value("ok").toBool() && wrote.value("bytes").toLongLong() == bytes.size() &&
          QDir::fromNativeSeparators(wrote.value("path").toString()) == binary.toLocalFile(),
          "new binary and absolute path");
    check(!bytes.isEmpty() && readAll(binary.toLocalFile()) == bytes, "actual stream bytes");
    const auto sent = panel.saveNew(ticket, "svg", view);
    check(sent.value("ok").toBool() && sent.value("bytes").toLongLong() == svg.size() &&
          !svg.isEmpty() && readAll(view.toLocalFile()) == svg, "saved view matches preview");
    std::cout << "[SHA256] INV_TEC_TEST.gds " << QCryptographicHash::hash(
        readAll(binary.toLocalFile()), QCryptographicHash::Sha256).toHex().constData() << '\n';
    std::cout << "[SHA256] INV_TEC_TEST.svg " << QCryptographicHash::hash(
        readAll(view.toLocalFile()), QCryptographicHash::Sha256).toHex().constData() << '\n';
    check(rejected(binary) && rejected(view, "svg"), "both previous files protected");
    const auto newer = panel.analyze("NEW_CELL").value("exportRevision").toString();
    check(!newer.isEmpty() && newer != ticket && rejected(file("stale.gds")), "stale ticket after new result");
    check(!panel.saveNew(newer, "gds", binary).value("ok").toBool() &&
          readAll(binary.toLocalFile()) == bytes, "different cell cannot overwrite");
    check(!panel.analyze("no spaces").value("ok").toBool() &&
          !panel.saveNew(newer, "svg", file("stale.svg")).value("ok").toBool(), "failure revokes ticket");
    const auto empty = panel.analyze({});
    check(!empty.value("ok").toBool() && empty.value("error").toString() == "Indique el nombre de la celda." &&
          !empty.contains("exportRevision"), "empty cell rejected without a save ticket");
    const auto unnamed = lab::physics::generateAndVerifyGdsii("");
    const auto omitted = lab::physics::generateAndVerifyGdsii();
    check(!unnamed.ok && unnamed.error == "Indique el nombre de la celda." && unnamed.gdsBytes.empty() &&
          omitted.ok && omitted.cellName == "CMOS_INV_X1", "omitted and explicitly empty cells differ");
    check(!QFile::exists(dir.filePath("stale.gds")) && !QFile::exists(dir.filePath("stale.svg")),
          "stale snapshots cannot create a file");

    constexpr int writers = 8;
    std::array<int, writers> won{};
    std::array<std::thread, writers> workers;
    std::barrier<> ready(writers);
    const QString racePath = dir.filePath("only-one.gds");
    for (int i = 0; i < writers; ++i) {
        workers[i] = std::thread([&, i]() {
            lab3d::GdsiiPanelExport writer;
            const auto key = writer.analyze(QStringLiteral("RACE_%1").arg(i)).value("exportRevision").toString();
            const auto target = QUrl::fromLocalFile(racePath);
            ready.arrive_and_wait();
            won[i] = writer.saveNew(key, "gds", target).value("ok").toBool() ? 1 : 0;
        });
    }
    for (auto& worker : workers) worker.join();
    const auto count = std::count(won.begin(), won.end(), 1);
    check(count == 1, "exactly one concurrent writer succeeds");
    if (count == 1) {
        const auto n = static_cast<int>(std::find(won.begin(), won.end(), 1) - won.begin());
        const auto winner = lab::physics::generateAndVerifyGdsii(QStringLiteral("RACE_%1").arg(n).toStdString());
        check(readAll(racePath) == streamBytes(winner), "complete stream from the winning writer");
    }
    std::cout << "[SUMMARY] gdsii_panel_export_tests: " << passed << " passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}
