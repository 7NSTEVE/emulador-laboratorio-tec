// Part of lab3d_ui_qt_events. Focus: --ui-test DIR --fuse-only.
// Virtual GDM in practices 7 -> 6. No desktop input and no direct success call.
// The negative cases also probe the two public bridge repair routes.
const auto panel = [&]() { return win->findChild<QQuickItem*>("fuseCutaway"); };
const auto atStep = [&](int step) {
    const auto* p = panel();
    return p && p->isVisible() && p->property("step").isValid() &&
           p->property("step").toInt() == step;
};
const auto available = [&](const QString& name) {
    const auto* button = win->findChild<QQuickItem*>(name);
    return button && button->isVisible() && button->isEnabled();
};
const auto click = [&](const QString& name) {
    return available(name) && clickItem(name);
};
const auto state = [&]() { return lab::benchStateToJson(bridge.state()); };
const auto openBranch = [&]() {
    return !bridge.output().dmmConnected && !bridge.output().dc.currents.count("DMM_BURDEN");
};
const auto leadsMatch = [&](bool red, bool black) {
    const auto& dm = bridge.state().dmm;
    bool redMesh = false, blackMesh = false;
    for (const auto& entry : bridge.dynamicMeshes()) {
        const auto mesh = entry.toMap();
        if (!mesh.value("externalLead").toBool()) continue;
        const auto key = mesh.value("traceKey").toString();
        redMesh |= key == "gdm:red";
        blackMesh |= key == "gdm:com";
    }
    return redMesh == red && blackMesh == black && (!dm.probeR.empty()) == red &&
        (!dm.probeB.empty()) == black && bridge.dmmProbes() == (red && black) &&
        bridge.dmmProbesDetached() == (!red && !black);
};
bridge.setPreset(6);
setViewAndWait(win, "GDM-8341");
const auto healthy = state();
const auto current = bridge.output().dmmMain.value;
const auto redEnd = QString::fromStdString(bridge.state().dmm.probeR);
const auto blackEnd = QString::fromStdString(bridge.state().dmm.probeB);
addCheck("r4_series_current", bridge.lowJack() && leadsMatch(true,true) &&
    !bridge.fuseOpen() && bridge.output().dmmConnected && !bridge.output().dmmMain.overload &&
    std::abs(current-.0151)<.0001, bridge.dmmText(), snap("16_series.png"));
bridge.setPreset(7);
addCheck("r4_jack_mismatch", bridge.jackMismatch() && !bridge.lowJack() && openBranch(),
    bridge.dmmText(), snap("17_mismatch.png"));
const bool trip = hit("GDM_JACK_MA") && bridge.fuseOpen() && bridge.lowJack() &&
    openBranch() && bridge.output().psuVout > 4.9;
addCheck("r4_fuse_reopens_circuit", trip, bridge.dmmText(), snap("18_open_fuse.png"));
bridge.setPreset(6);
waitRenderedFrames(win,3);
const bool carried = bridge.fuseOpen() && openBranch();
const auto blocked = [&](const QString& name, bool red, bool black) {
    waitRenderedFrames(win,2);
    const auto before = state();
    const auto* button = win->findChild<QQuickItem*>("repairFuse");
    const bool visual = leadsMatch(red,black);
    const bool gated = !bridge.canReplaceFuse() && bridge.fuseOpen() && openBranch() &&
        button && button->isVisible() && !button->isEnabled() && clickItem("repairFuse") && !panel();
    const bool rejected = !bridge.repairFuse() && bridge.repairAllFaultsNow() == 0 &&
        bridge.fuseOpen() && openBranch() && state() == before;
    const auto shot = red && !black ? snap("18a_red_only.png") : QString{};
    const bool detached = click("practiceLeads") && leadsMatch(false,false) &&
        bridge.canReplaceFuse() && bridge.fuseOpen() && openBranch() && available("repairFuse");
    addCheck(name, visual && gated && rejected && detached,
        QString("red=%1 COM=%2 meshes=%3 gated=%4 direct/global rejected=%5 detached=%6")
            .arg(red).arg(black).arg(visual).arg(gated).arg(rejected).arg(detached), shot);
};
blocked("r4_fuse_guard_two", true, true);
// Nonempty arguments relocate just that endpoint. Seed one lead after removing both.
bridge.setDmmEndpoints(redEnd, QString{});
blocked("r4_fuse_guard_red", true, false);
bridge.setDmmEndpoints(QString{}, blackEnd);
blocked("r4_fuse_guard_black", false, true);

const auto unchanged = state();
const auto meshes = bridge.dynamicMeshes();
const bool undo = bridge.canUndo(), redo = bridge.canRedo();
const auto untouched = [&]() {
    return bridge.canReplaceFuse() && bridge.fuseOpen() && openBranch() && state() == unchanged &&
        bridge.dynamicMeshes() == meshes && bridge.canUndo() == undo && bridge.canRedo() == redo;
};
const auto settle = [&]() {
    pumpEventsMs(520); // longer than the visible transfer; do not sample a tween mid-flight
    waitRenderedFrames(win,2);
};
const auto enter = [&]() {
    if (!click("repairFuse")) return false;
    settle();
    return atStep(0) && !available("fuseConfirm") && untouched();
};
const auto unloaded = [&]() {
    // The modal owns a second View3D. A hidden but still allocated cutaway is a regression.
    waitRenderedFrames(win,3);
    return !panel() && !win->findChild<QObject*>("fuseTweezers");
};
const QStringList actions{"fuseExtract","fusePick","fuseSeat"};
int cancellations = 0;
for (int stop = 0; stop <= actions.size(); ++stop) {
    bool ok = enter();
    for (int i = 0; i < stop && ok; ++i) {
        const bool pressed = click(actions.at(i));
        settle();
        ok = pressed && atStep(i+1) && untouched() && (available("fuseConfirm") == (i==2));
    }
    const bool closed = click("fuseCancel") && unloaded() && untouched();
    if (ok && closed) ++cancellations;
}
addCheck("r4_fuse_cancel", cancellations == 4,
    QString("%1/4 stages: identical serialized circuit, meshes and undo/redo availability; unloaded").arg(cancellations));
// A lead restored elsewhere (e.g. live bridge) invalidates the user's pending edit.
const bool pending = enter();
bridge.setDmmEndpoints(QString{}, blackEnd);
const bool aborted = unloaded() && bridge.fuseOpen() && !bridge.canReplaceFuse() &&
    leadsMatch(false,true) && openBranch() && !available("fuseConfirm");
const bool clear = click("practiceLeads") && untouched();
addCheck("r4_fuse_stale_session", pending && aborted && clear,
    QString("entered=%1 aborted on COM=%2 detached again=%3").arg(pending).arg(aborted).arg(clear));

// Project the real mesh into the View3D. Send the click through Qt's event
// dispatcher; the native pick, not a direct call to the QML action, must advance it.
const auto pick = [&](int step) {
    QVariant target;
    if (!atStep(step) || !QMetaObject::invokeMethod(panel(), "pickTarget",
        Q_RETURN_ARG(QVariant, target)) || !target.canConvert<QPointF>()) return false;
    const auto point = target.toPointF();
    if (!QRectF(0,0,win->width(),win->height()).contains(point)) return false;
    sendQtMouseClick(win,point);
    settle();
    return atStep(step+1) && untouched() && (available("fuseConfirm") == (step==2));
};
// All lengths in this educational cutaway are in mm. Read the instantiated
// models' transforms; missing geometry must not look like a zero-distance fit.
const auto vectorOf = [&](const char* name, const char* prop) {
    const auto* node = win->findChild<QObject*>(QString::fromLatin1(name));
    const auto v = node ? node->property(prop) : QVariant{};
    if (!v.canConvert<QVector3D>()) {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        return QVector3D(nan,nan,nan);
    }
    return v.value<QVector3D>();
};
const auto pos = [&](const char* name) { return vectorOf(name,"scenePosition"); };
const auto extent = [&](const char* name) { return vectorOf(name,"scale") * 100.f; };
// Test the rendered mesh, not just the scale of a potentially empty model.
// The stock and rolled profiles use a canonical +/-50 local bounding box.
// Width/height/depth in mm are then set by the transforms measured below.
const auto meshEnvelope = [&](const char* name, int minimumVertices) {
    const auto* part = win->findChild<QObject*>(QString::fromLatin1(name));
    const auto* g = part ? part->property("geometry").value<QQuick3DGeometry*>() : nullptr;
    if (!g || g->primitiveType() != QQuick3DGeometry::PrimitiveType::Triangles ||
        g->stride() <= 0 || g->indexData().isEmpty()) return false;
    using Attr = QQuick3DGeometry::Attribute;
    int xyz = -1, normal = -1;
    for (int a = 0; a < g->attributeCount(); ++a) {
        const auto field = g->attribute(a);
        if (field.componentType != Attr::F32Type) continue;
        if (field.semantic == Attr::PositionSemantic) xyz = field.offset;
        if (field.semantic == Attr::NormalSemantic) normal = field.offset;
    }
    const auto vertices = g->vertexData();
    if (xyz < 0 || normal < 0 || std::max(xyz, normal) + int(3*sizeof(float)) > g->stride() ||
        vertices.size()%g->stride() || vertices.size()/g->stride() < minimumVertices) return false;
    float lo[3] = {51,51,51}, hi[3] = {-51,-51,-51};
    for (qsizetype off = 0; off < vertices.size(); off += g->stride()) {
        float p[3], n[3];
        std::memcpy(p, vertices.constData()+off+xyz, sizeof(p));
        std::memcpy(n, vertices.constData()+off+normal, sizeof(n));
        const float norm2 = n[0]*n[0]+n[1]*n[1]+n[2]*n[2];
        if (!std::isfinite(norm2) || std::abs(norm2-1.f) > .01f) return false;
        for (int a = 0; a < 3; ++a) {
            if (!std::isfinite(p[a])) return false;
            lo[a] = std::min(lo[a],p[a]);
            hi[a] = std::max(hi[a],p[a]);
        }
    }
    for (int a = 0; a < 3; ++a)
        if (std::abs(lo[a]+50.f) > .05f || std::abs(hi[a]-50.f) > .05f) return false;
    return true;
};
// Inspection frames each cartridge in its own working position without
// changing the preview, the real circuit or the ability to cancel. Exercise
// all four stages, including preview after the replacement has been seated.
bool gripFraming=false;
double clearImageMm=-1., frameMarginMm=-1.;
const auto inspectFuse = [&](int stage, const QString& filename) {
    const auto* camera = win->findChild<QObject*>("fuseOptics");
    const auto* view = win->findChild<QQuickItem*>("fuseViewport");
    if (!atStep(stage) || !camera || !view || !untouched()) return false;
    const auto scale = [&]() { return camera->property("horizontalMagnification").toDouble(); };
    const double base = scale();
    const auto p0 = pos("fuseSpent"), p1 = pos("fuseCartridge");
    if (!click("fuseDetail")) return false;
    waitRenderedFrames(win,3);
    QVariant target;
    const bool projected = atStep(stage) && panel()->property("detailView").toBool()
        && scale() > 2*base && base > 0 &&
        QMetaObject::invokeMethod(panel(),"pickTarget",Q_RETURN_ARG(QVariant,target)) &&
        target.canConvert<QPointF>() && view->boundingRect().contains(view->mapFromScene(target.toPointF()));
    if (stage==2 && projected) {
        QVariant centres;
        if (QMetaObject::invokeMethod(panel(),"projectedSpacing",Q_RETURN_ARG(QVariant,centres)) &&
            centres.canConvert<QPointF>()) {
            const auto y=centres.toPointF();
            const auto oldRadius=extent("spentCapA").z()*.5;
            const auto newRadius=extent("fuseCapA").z()*.5;
            clearImageMm=(y.y()-y.x())/scale()-oldRadius-newRadius;
            frameMarginMm=std::min(y.x()/scale()-oldRadius,(view->height()-y.y())/scale()-newRadius);
            gripFraming=oldRadius>3 && newRadius>3 && clearImageMm>2 && frameMarginMm>1;
        }
    }
    const auto shot = snap(filename);
    const bool returned = click("fuseDetail") && atStep(stage) && !panel()->property("detailView").toBool()
        && std::abs(scale()-base) < .001;
    return projected && !shot.isEmpty() && returned && untouched() &&
           (pos("fuseSpent")-p0).length() < .001f && (pos("fuseCartridge")-p1).length() < .001f;
};
const bool opened = enter();
const bool macroOpen = opened && inspectFuse(0,"18a_detail_open.png");
const auto origin = pos("fuseSpent");
const bool extracted = opened && pick(0);
const auto travel = (pos("fuseSpent") - origin).length();
addCheck("r4_fuse_extract_3d", extracted && travel > 5.f,
    QString("3D pick; spent cartridge moved %1 mm; fuse still open").arg(travel,0,'f',3),
    snap("18b_extracted.png"));
const bool macroTray = extracted && inspectFuse(1,"18b_detail_spare.png");
const bool held = pick(1);
const auto mid = pos("fuseCartridge");
const auto jawA = pos("fuseJawA"), jawB = pos("fuseJawB");
const auto gap = std::abs(jawA.z() - jawB.z()) - .5f*(extent("fuseJawA").z() + extent("fuseJawB").z());
const auto diameter = extent("spareGlass").z();
const auto offCenter = ((jawA + jawB)*.5f - mid).length();
constexpr float eps = .05f;
const bool jawsRendered = meshEnvelope("fuseJawA",48) && meshEnvelope("fuseJawB",48);
addCheck("r4_fuse_grip_3d", held && jawsRendered && std::abs(gap-diameter) < eps && diameter > 0.f && offCenter < eps &&
    mid.y() - origin.y() > 5.f && std::abs(jawA.y()-jawB.y()) < eps,
    QString("3D pick; jaw opening %1 mm, centering error %2 mm, lift %3 mm; rounded jaw meshes=%4")
        .arg(gap,0,'f',3).arg(offCenter,0,'f',3).arg(mid.y()-origin.y(),0,'f',3).arg(jawsRendered),
    snap("18c_tweezers.png"));
const bool macroGrip = held && inspectFuse(2,"18c_detail_grip.png");
addCheck("r4_fuse_grip_framing",macroGrip && gripFraming,
         QString("Projected ferrule gap=%1 mm; top/bottom viewport clearance >= %2 mm")
             .arg(clearImageMm,0,'f',3).arg(frameMarginMm,0,'f',3));
const bool seated = pick(2);
const auto contactError = [&](const char* cap, const char* contact) {
    auto offset = pos(cap) - pos(contact);
    offset.setY(offset.y() - .5f*(extent(cap).z() + extent(contact).y()));
    return offset.length();
};
const auto errA = contactError("fuseCapA","fuseContactA");
const auto errB = contactError("fuseCapB","fuseContactB");
const auto seatedCenter = pos("fuseCartridge");
const bool seatsRendered = meshEnvelope("fuseCapA",300) && meshEnvelope("fuseCapB",300) &&
    meshEnvelope("fuseContactA",48) && meshEnvelope("fuseContactB",48);
addCheck("r4_fuse_seat_3d", seated && seatsRendered && errA < eps && errB < eps &&
    (seatedCenter-origin).length() < eps && (mid-seatedCenter).length() > 5.f,
    QString("3D pick; cap/holder contact errors %1 / %2 mm; model still uncommitted; cap/contact meshes=%3")
        .arg(errA,0,'f',3).arg(errB,0,'f',3).arg(seatsRendered), snap("18d_seated.png"));
const bool macroContact = seated && inspectFuse(3,"18d_detail_contact.png");
addCheck("r4_fuse_inspection", macroOpen && macroTray && macroGrip && macroContact,
    QString("Optical inspection and return: open=%1 tray=%2 grip=%3 seat=%4; no state change")
        .arg(macroOpen).arg(macroTray).arg(macroGrip).arg(macroContact));
auto expected = bridge.state();
expected.dmm.fuseOpen = false;
const bool repair = click("fuseConfirm") && unloaded() && !bridge.fuseOpen() &&
    !bridge.canReplaceFuse() && leadsMatch(false,false) && openBranch() &&
    state() == lab::benchStateToJson(expected);
addCheck("r4_fuse_commit", repair, "Only fuse changed; no current before reconnection");
const bool restored = click("practiceLeads") && leadsMatch(true,true) &&
    bridge.output().dmmConnected && bridge.output().dc.currents.count("DMM_BURDEN") &&
    !bridge.output().dmmMain.overload && std::abs(bridge.output().dmmMain.value-.0151)<.0001 &&
    std::abs(bridge.output().dmmMain.value-current)<1.e-8 && state()==healthy;
addCheck("r4_fuse_latch_and_restore", carried && repair && restored,
    QString("latched=%1 replaced=%2 restored=%3; baseline %4 mA, now %5 mA")
        .arg(carried).arg(repair).arg(restored).arg(current*1000.,0,'f',6)
        .arg(bridge.output().dmmMain.value*1000.,0,'f',6), snap("18e_restored.png"));
