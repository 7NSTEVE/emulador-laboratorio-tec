// Exercise the real Qt delegates, routed modules, and bench identity, not just the catalog.
// Included in main.cpp's --curriculum-only branch; no calls to loadTecLab from the test.
{
    bridge.selectTecArea(QStringLiteral("ALL"));
    bridge.selectTecCourse(QStringLiteral("ALL"));
    win->setProperty("labsSubTab", 0);
    win->setProperty("labsPanelOpen", true);
    waitRenderedFrames(win, 2);
    const auto practices = bridge.tecCurriculumPracticesModel();
    const auto visibleItem = [&](const QString& name) -> QQuickItem* {
        QList<QQuickItem*> todo{win->contentItem()};
        while (!todo.isEmpty()) {
            auto* item = todo.takeLast();
            if (!item->isVisible()) continue;
            if (item->objectName() == name) return item;
            todo.append(item->childItems());
        }
        return nullptr;
    };
    const auto focusedCard = [&](const QString& id) {
        win->setProperty("labsPanelOpen", true);
        waitRenderedFrames(win, 2);
        const auto name = "practiceEntry_" + id;
        auto* card = visibleItem(name);
        if (!card) return false;
        card->forceActiveFocus(Qt::TabFocusReason);
        waitRenderedFrames(win, 2);
        auto* viewport = visibleItem("curriculumPracticeScroll");
        auto* focused = visibleItem(name);
        return focused && focused->hasActiveFocus() && viewport &&
            viewport->contains(viewport->mapFromScene(itemCenter(name)));
    };
    const auto routeOk = [&](const QVariantMap& row) {
        const auto id = row.value("id").toString();
        const auto kind = row.value("benchKind").toString();
        if (id.isEmpty() || bridge.tecLabId() != id) return false;
        const bool guide = win->property("labsPanelOpen").toBool();
        const bool digital = win->property("arduinoPanelOpen").toBool();
        const bool analysis = win->property("analysisPanelOpen").toBool();
        if (int(guide) + int(digital) + int(analysis) != 1) return false;
        const int a = win->property("analysisSubTab").toInt();
        const int d = win->property("digitalSubTab").toInt();
        if (kind == "BreadboardCircuit" || id == "digital_gray_counter")
            return guide && win->property("labsSubTab").toInt() == 0;
        if (kind == "AcBodeBench") return analysis && a == 0;
        if (kind == "ControlSystemBench") return analysis && a == 1;
        if (kind == "ArduinoBench") return digital && d == 0;
        if (kind == "RiscvBench") return digital && d == 1;
        if (kind == "VerilogVcdBench" || id == "digital_multiplier_fsm")
            return digital && d == 2;
        if (!analysis || a != 2) return false;
        const auto mode = bridge.signalsEmMap().value("mode").toString();
        if (kind == "EmSmithBench") return mode == "smith";
        if (kind == "BiomedicalAds1115Bench") return mode == "ads1115_ppg";
        if (id == "signals_am_dsbsc_modem") return mode == "am_dsb_sc";
        if (id == "signals_digital_qpsk_ber") return mode == "qpsk";
        return false;
    };
    QSet<QString> ids, kinds;
    QStringList errors;
    QString guideShot;
    bool guideInView = false, returnedToCard = false;
    for (const auto& entry : practices) {
        const auto row = entry.toMap();
        const auto id = row.value("id").toString();
        const auto kind = row.value("benchKind").toString();
        ids.insert(id);
        kinds.insert(kind);
        if (!focusedCard(id)) errors << id + ":focus";
        else if (!clickItem("practiceEntry_" + id)) errors << id + ":hit";
        else if (!routeOk(row)) errors << id + ":route(" + bridge.tecLabId() + ")";
        else if (guideShot.isEmpty() && kind == "BreadboardCircuit") {
            guideShot = snap("curriculum_active_guide.png");
            const auto visibleInGuide = [&](const QString& name) {
                auto* viewport = visibleItem("curriculumPracticeScroll");
                auto* target = visibleItem(name);
                return viewport && target &&
                    viewport->mapRectToScene(viewport->boundingRect()).contains(
                        target->mapRectToScene(target->boundingRect()));
            };
            guideInView = visibleInGuide("backToPracticeList") && visibleInGuide("activePracticeTitle");
            if (guideInView && clickItem("backToPracticeList")) {
                auto* origin = visibleItem("practiceEntry_" + id);
                returnedToCard = origin && origin->hasFocus() &&
                    visibleInGuide("practiceEntry_" + id) && bridge.tecLabId() == id;
            }
        }
    }
    addCheck("curriculum_practice_guide_return_qt", guideInView && returnedToCard,
        QString("guide and Back visible=%1, original card focused and visible without changing exercise=%2")
            .arg(guideInView).arg(returnedToCard), guideShot);
    addCheck("curriculum_practice_routes_mouse_qt",
        ids.size() == practices.size() && ids.size() >= 62 && kinds.size() >= 10 && errors.isEmpty(),
        QString("real Qt clicks: rows=%1, unique=%2, kinds=%3, failures=%4 [%5]")
            .arg(practices.size()).arg(ids.size()).arg(kinds.size()).arg(errors.size()).arg(errors.join(", ")), guideShot);

    // At least one real keyboard activation per bank kind, including numeric Enter.
    QSet<QString> keyed;
    QStringList keyErrors;
    constexpr int keys[] = {Qt::Key_Return, Qt::Key_Enter, Qt::Key_Space};
    for (const auto& entry : practices) {
        const auto row = entry.toMap();
        const auto id = row.value("id").toString();
        const auto kind = row.value("benchKind").toString();
        if (keyed.contains(kind)) continue;
        const auto key = keys[keyed.size() % 3];
        keyed.insert(kind);
        if (!focusedCard(id)) {
            keyErrors << id + ":focus";
            continue;
        }
        QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier);
        QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier);
        QCoreApplication::sendEvent(win, &down);
        QCoreApplication::sendEvent(win, &up);
        waitRenderedFrames(win, 2);
        if (!routeOk(row)) keyErrors << id + ":route(" + bridge.tecLabId() + ")";
    }
    addCheck("curriculum_practice_routes_keyboard_qt", keyed.size() >= 10 && keyErrors.isEmpty(),
        QString("Return, numeric Enter, Space after Qt focus; kinds=%1, failures=%2 [%3]")
            .arg(keyed.size()).arg(keyErrors.size()).arg(keyErrors.join(", ")));
}
