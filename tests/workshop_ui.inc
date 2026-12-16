// Dedicated --ui-test DIR --workshop-only scenario. The only action path is
// real Qt pointer dispatch to the selector and projected View3D workpiece.
// Direct writes here are test inputs (HEX and setpoint), never result state.
const auto initialBench = lab::benchStateToJson(bridge.state());
const auto originalMeshes = bridge.dynamicMeshes();
const bool originalUndo = bridge.canUndo(), originalRedo = bridge.canRedo();
const auto unchangedBench = [&]() {
    return lab::benchStateToJson(bridge.state()) == initialBench && bridge.dynamicMeshes() == originalMeshes
        && bridge.canUndo() == originalUndo && bridge.canRedo() == originalRedo;
};
const bool launched = clickItem("btnWorkshop");
waitRenderedFrames(win, 4);
auto* coupon = win->findChild<QObject*>("workshopCoupon");
auto* scene = win->findChild<QQuickItem*>("workshopScene");
const bool ready = launched && coupon && scene && scene->isVisible() && unchangedBench();
addCheck("wk_open", ready, "Workshop loaded in main window; active bench unchanged", snap("01_workshop.png"));
if (ready) {
    const auto value = [&](const char* field) { return coupon->property(field); };
    const auto prop = [&](const char* id, const char* field) {
        const auto* child = win->findChild<QObject*>(QString::fromLatin1(id));
        return child ? child->property(field) : QVariant{};
    };
    const auto positionOf = [&](const char* id) { return prop(id, "scenePosition").value<QVector3D>(); };
    // Read positions and triangle indices from the active Qt geometry; a
    // QObject, empty buffer or ideal centre by itself must not imply a fit.
    struct WorkshopSurface {
        std::vector<QVector3D> points;
        std::vector<quint32> indices;
        bool available() const { return !points.empty() && !indices.empty(); }
        double volume() const {
            double signedVolume=0;
            if (!available()) return 0;
            const auto origin=points.front();
            for (size_t i=0;i<indices.size();i+=3) {
                const auto a=points[indices[i]]-origin;
                const auto b=points[indices[i+1]]-origin;
                const auto c=points[indices[i+2]]-origin;
                signedVolume+=QVector3D::dotProduct(a,QVector3D::crossProduct(b,c))/6.;
            }
            return std::abs(signedVolume);
        }
    };
    const auto surface=[&](const QString& objectName, const QObject* selectedPart=nullptr) -> WorkshopSurface {
        const auto* part=selectedPart ? selectedPart : win->findChild<QObject*>(objectName);
        const auto* mesh=part ? part->property("geometry").value<QQuick3DGeometry*>() : nullptr;
        if (!mesh || !part->property("visible").toBool() ||
            mesh->primitiveType()!=QQuick3DGeometry::PrimitiveType::Triangles) return {};
        using Attr=QQuick3DGeometry::Attribute;
        int xyz=-1, bytes=0;
        for (int i=0;i<mesh->attributeCount();++i) {
            const auto attr=mesh->attribute(i);
            if (attr.semantic==Attr::PositionSemantic && attr.componentType==Attr::F32Type) xyz=attr.offset;
            if (attr.semantic==Attr::IndexSemantic) {
                if (attr.componentType==Attr::U16Type) bytes=2;
                if (attr.componentType==Attr::U32Type || attr.componentType==Attr::I32Type) bytes=4;
            }
        }
        const auto data=mesh->vertexData(), ix=mesh->indexData();
        const int stride=mesh->stride();
        if (xyz<0 || stride<xyz+int(3*sizeof(float)) || bytes==0 ||
            data.isEmpty() || data.size()%stride || ix.isEmpty() || ix.size()%(3*bytes)) return {};
        const auto base=part->property("scenePosition").value<QVector3D>();
        const auto rot=part->property("sceneRotation").value<QQuaternion>();
        const auto scale=part->property("sceneScale").value<QVector3D>();
        WorkshopSurface sample;
        for (qsizetype off=0;off<data.size();off+=stride) {
            float p[3];
            std::memcpy(p,data.constData()+off+xyz,sizeof(p));
            const auto point=base+rot.rotatedVector(QVector3D(p[0],p[1],p[2])*scale);
            if (!std::isfinite(point.lengthSquared())) return {};
            sample.points.push_back(point);
        }
        for (qsizetype off=0;off<ix.size();off+=bytes) {
            quint32 i=0;
            if (bytes==2) {
                quint16 j;
                std::memcpy(&j,ix.constData()+off,sizeof(j));
                i=j;
            } else std::memcpy(&i,ix.constData()+off,sizeof(i));
            if (i>=sample.points.size()) return {};
            sample.indices.push_back(i);
        }
        return sample;
    };
    const auto limitsY=[](const WorkshopSurface& sample) {
        float low=1.e6f, high=-1.e6f;
        for (const auto& p:sample.points) {
            low=std::min(low,p.y());
            high=std::max(high,p.y());
        }
        return std::make_pair(low,high);
    };

    const auto choose = [&](const QString& id) {
        return clickItem("wk_" + id) && value("key").toString() == id && value("feedback").toString().isEmpty();
    };
    // Opt-in photo QA: capture the selected tools before touching the workpiece.
    // This exercises the same selector/pick coordinates as the functional test,
    // leaves the coupon pristine, and does not imply photographic equivalence.
    if (cliArgs.contains("--workshop-media")) {
        const QStringList tools{"tool_esd_kit", "tool_flush_cutter", "tool_wire_stripper",
            "tool_crimper", "tool_soldering_iron", "tool_continuity_probe", "tool_microscope",
            "tool_thermal_cam", "tool_desolder_pump", "tool_hot_air", "tool_bga_rework",
            "tool_ultrasonic_cleaner", "tool_programmer", "tool_screwdriver_kit"};
        for (const auto& tool : tools) {
            QVariant target;
            const bool selected = choose(tool);
            // Allow real animation to arrive at its rest pose before measuring or grabbing.
            if (selected) pumpEventsMs(650);
            const bool projected = QMetaObject::invokeMethod(scene, "pickTarget", Q_RETURN_ARG(QVariant,target)) &&
                target.canConvert<QPointF>() && QRectF(0,0,win->width(),win->height()).contains(target.toPointF());
            const auto* head = win->findChild<QObject*>("wkHead_" + tool);
            const bool modeled = head && head->property("visible").toBool();
            const bool intact = unchangedBench() && value("operations").toInt() == 0;
            const auto png = selected ? snap("visual_" + tool + ".png") : QString{};
            const QPointF pt = target.toPointF();
            addCheck("wk_visual_" + tool, selected && modeled && projected && intact && !png.isEmpty(),
                QString("Selected tool, visible 3D model, target (%1,%2), no bench operation").arg(pt.x(),0,'f',1).arg(pt.y(),0,'f',1),png);
            // Use the actual detail control. Never synthesize a camera pose or
            // assume a visible QObject also appears in the photographed frame.
            const bool inspect = selected && clickItem("wkInspect") && scene->property("inspecting").toBool();
            waitRenderedFrames(win,3);
            const auto macro = inspect ? snap("detalle_" + tool + ".png") : QString{};
            const bool back = clickItem("wkInspect") && !scene->property("inspecting").toBool();
            addCheck("wk_detail_" + tool, inspect && back && !macro.isEmpty() && unchangedBench()
                && value("operations").toInt()==0, "Inspection and return without contact; photo for visual QA",macro);
        }
        clickItem("workshopReset");
    }
    const auto pick = [&](bool accept = true) {
        QVariant target;
        if (!QMetaObject::invokeMethod(scene, "pickTarget", Q_RETURN_ARG(QVariant,target)) ||
            !target.canConvert<QPointF>()) return false;
        const auto before = value("operations").toInt();
        const auto p = target.toPointF();
        if (!QRectF(0,0,win->width(),win->height()).contains(p)) return false;
        sendQtMouseClick(win,p);
        return value("accepted").toBool() == accept && !value("feedback").toString().isEmpty()
            && value("operations").toInt() == before + (accept ? 1 : 0);
    };
    // Additional reference photos. Observe the actual indexed shell/bit on
    // the GUI thread while the accepted operation is animated. A low camera
    // captures the REST pose; a sampled minimum is not proof of an exact
    // contact or of constant sampling rate. Never replay the operation.
    const auto profilePick = [&](bool iron) {
        if (!cliArgs.contains("--workshop-media")) return pick();
        const QString tool = iron ? "tool_soldering_iron" : "tool_programmer";
        const auto* selected = win->findChild<QObject*>("wkHead_" + tool);
        const int before = value("operations").toInt();
        const QObject* basePart = nullptr;
        float low = 1.e6f;
        if (selected) {
            for (const auto* piece : selected->findChildren<QObject*>()) {
                if (piece->metaObject()->indexOfProperty("geometry")<0) continue;
                const auto mesh = surface(QString{},piece);
                if (!mesh.available()) continue;
                const auto bottom = limitsY(mesh).first;
                if (bottom<low) { low=bottom; basePart=piece; }
            }
        }
        int samples = 0;
        float sampledMin = 1.e6f;
        bool applied = false;
        {
            QObject life;
            if (basePart) QObject::connect(basePart,&QObject::destroyed,&life,[&]{ basePart=nullptr; });
            QObject::connect(win,&QQuickWindow::afterAnimating,&life,[&]{
                if (!basePart || value("operations").toInt()!=before+1) return;
                const auto moving = surface(QString{},basePart);
                if (!moving.available()) return;
                sampledMin = std::min(sampledMin,limitsY(moving).first);
                ++samples;
            });
            applied = pick();
            pumpEventsMs(550);
        }
        const auto fixture = surface(iron ? "wkFillet" : "wkCopper");
        const auto topY = limitsY(fixture).second;
        const auto atRest = basePart ? surface(QString{},basePart) : WorkshopSurface{};
        const auto yRest = limitsY(atRest).first;
        const auto at = scene->mapToScene(QPointF(scene->width()*.5,scene->height()*.5));
        // Wheel, not the working-end preset: the latter may deliberately
        // show a seated tool after the action. Always compare the same pose.
        sendQtMouseWheel(win,at,480);
        const bool inspect = scene->property("inspection").toDouble()>2.;
        const auto targetYaw = iron ? 0. : -33.;
        if (inspect) {
            const auto dx = (scene->property("yaw").toDouble()-targetYaw)/.44;
            sendQtMouseDrag(win,at,at+QPointF(dx,-110.));
            waitRenderedFrames(win,3);
        }
        const double yaw = scene->property("yaw").toDouble();
        const double tilt = scene->property("elevation").toDouble();
        const auto path = inspect ? snap(iron ? "02d_iron_profile.png" : "09b_isp_profile.png") : QString{};
        const bool back = clickItem("wkInspect") && !scene->property("inspecting").toBool();
        const bool documented = applied && atRest.available() && fixture.available() && samples>0
            && inspect && std::abs(yaw-targetYaw)<1. && std::abs(tilt-18.)<1.
            && !path.isEmpty() && back && unchangedBench() && value("operations").toInt()==before+1;
        addCheck(iron ? "wk_iron_profile" : "wk_isp_profile", documented,
            QString("Rest photo yaw=%1 tilt=%2; indexed rest low=%3 mm; min Y observed=%4 mm in %5 frames; "
                    "fixture high=%6 mm; observed signed Y separation=%7 mm (not a contact test)")
                .arg(yaw).arg(tilt).arg(yRest).arg(sampledMin).arg(samples).arg(topY).arg(sampledMin-topY),path);
        return applied;
    };
    const auto detail = [&]() {
        return value("key").toString() + ": " + value("feedback").toString();
    };
    const auto continuity = [&]() {
        return choose("tool_continuity_probe") && pick() && value("probeCount").toInt() == 1
            && value("probeAmps").toDouble() == 0 && value("target").toString() == "b"
            && pick() && value("probeCount").toInt() == 2;
    };
    // The crosshair must still agree with Qt's projected world position
    // after a real drag and wheel event, not just the original camera angle.
    QVariant projectedBefore, projectedAfter;
    const bool selectedView = choose("tool_hot_air") &&
        QMetaObject::invokeMethod(scene, "pickTarget", Q_RETURN_ARG(QVariant,projectedBefore));
    const auto startView = projectedBefore.toPointF();
    if (selectedView) {
        sendQtMouseDrag(win,startView,startView+QPointF(-52,27));
        sendQtMouseWheel(win,startView,120);
    }
    const bool movedView = selectedView && std::abs(scene->property("yaw").toDouble()) > 10 &&
        scene->property("elevation").toDouble() > 60 && scene->property("inspection").toDouble() > 1.2 &&
        value("operations").toInt()==0 && value("feedback").toString().isEmpty() &&
        QMetaObject::invokeMethod(scene, "pickTarget", Q_RETURN_ARG(QVariant,projectedAfter));
    const auto markerPt = scene->mapToScene(prop("wkMarker","projectedPoint").toPointF());
    const auto difference = markerPt - projectedAfter.toPointF();
    const auto projectionError = std::hypot(difference.x(),difference.y());
    const bool guardedView = movedView && projectionError < 1.1 && pick(false) &&
        value("feedback").toString().contains("ESD") && value("smdInstalled").toBool();
    const bool resetView = clickItem("wkInspect") && !scene->property("inspecting").toBool();
    addCheck("wk_optical_alignment", guardedView && resetView && unchangedBench(),
        QString("Qt drag + wheel, projection error=%1 px, ungrounded operation rejected=%2")
        .arg(projectionError,0,'f',3).arg(guardedView));

    const bool noGround = choose("tool_hot_air") && pick(false) && value("smdInstalled").toBool()
        && value("smdC").toDouble() == 23 && value("timeSec").toDouble() == 0;
    const bool noStrip = choose("tool_wire_stripper") && pick(false) && value("bareMm").toInt()==0;
    const bool noCrimp = choose("tool_crimper") && pick(false) && !value("crimped").toBool();
    const bool noSolder = choose("tool_soldering_iron") && pick(false) && !value("soldered").toBool();
    addCheck("wk_interlocks", noGround && noStrip && noCrimp && noSolder,
        QString("no ground=%1; no cut=%2; no exposed copper=%3; no terminal=%4").arg(noGround).arg(noStrip).arg(noCrimp).arg(noSolder));

    const bool ground = choose("tool_esd_kit") && pick() && value("grounded").toBool()
        && prop("wkStrap","visible").toBool() && std::abs(value("esdVolts").toDouble() - 1000*std::exp(-10.0)) < 1.e-6;
    addCheck("wk_tool_esd_kit", ground, detail());
    const bool bandCamera = ground && clickItem("wkInspect");
    waitRenderedFrames(win,3);
    const auto button=surface("wkWornSnap"), cord=surface("wkWornCoil");
    const auto stud=positionOf("wkStudTop"), snapBase=positionOf("wkWornSnap");
    const auto outerBand=surface("wkWornOuter"), innerBand=surface("wkWornInside");
    const double seatError=std::abs(limitsY(button).first-(stud.y()+prop("wkStudTop","dy").toDouble()*.5));
    const double axisError=std::hypot(stud.x()-snapBase.x(),stud.z()-snapBase.z());
    const auto edgeCentre=[&](bool end) {
        const int count=prop("wkWornCoil","wireSides").toInt();
        QVector3D v;
        if (count<5 || cord.points.size()<2*size_t(count)) return QVector3D(1.e5f,0,0);
        for (int j=0;j<count;++j)
            v+=cord.points[end ? cord.points.size()-1-size_t(j) : size_t(j)];
        return v/float(count);
    };
    const auto leadError=std::max((edgeCentre(false)-positionOf("wkWornElbow")).length(),
                                  (edgeCentre(true)-positionOf("wkWornSleeve")).length());
    // Check a real UV seam: distinct U at the same 3D position, both
    // circumferential faces spanning one complete woven texture.
    const auto hasSeam = [&](const char* id,const WorkshopSurface& skin) {
        const auto* part=win->findChild<QObject*>(QString::fromLatin1(id));
        const auto* mesh=part ? part->property("geometry").value<QQuick3DGeometry*>() : nullptr;
        if (!skin.available() || !mesh) return false;
        int offset=-1;
        using Attr=QQuick3DGeometry::Attribute;
        for (int i=0;i<mesh->attributeCount();++i) {
            const auto a=mesh->attribute(i);
            if (a.semantic==Attr::TexCoordSemantic && a.componentType==Attr::F32Type) offset=a.offset;
        }
        if (offset<0 || mesh->stride()<offset+int(2*sizeof(float))) return false;
        const auto bytes=mesh->vertexData();
        int seams=0;
        double minV=1., maxV=0.;
        QVector3D first;
        bool start=false;
        for (size_t i=0;i<skin.points.size();++i) {
            float uv[2];
            std::memcpy(uv,bytes.constData()+i*mesh->stride()+offset,sizeof(uv));
            if (!std::isfinite(uv[0]) || !std::isfinite(uv[1])) return false;
            minV=std::min(minV,double(uv[1])); maxV=std::max(maxV,double(uv[1]));
            if (std::abs(uv[0])<1.e-4) {first=skin.points[i]; start=true;}
            if (start && std::abs(uv[0]-1.)<1.e-4 && (first-skin.points[i]).length()<.001f) {
                ++seams; start=false;
            }
        }
        return seams>=4 && maxV-minV>.9;
    };
    const bool uvOuter=hasSeam("wkWornOuter",outerBand), uvInner=hasSeam("wkWornInside",innerBand);
    const auto bandShot=bandCamera ? snap("01b_esd_ground.png") : QString{};
    const bool backFromCuff=bandCamera && clickItem("wkInspect") && !scene->property("inspecting").toBool();
    addCheck("wk_esd_rendered_datums",backFromCuff && !bandShot.isEmpty() &&
        button.available() && cord.available() && seatError<.001 && axisError<.001 && leadError<.001 &&
        uvOuter && uvInner && unchangedBench(),
        QString("Stud seat=%1, axis=%2, worst cord-end offset=%3 mm; UV outer/inner=%4/%5")
            .arg(seatError).arg(axisError).arg(leadError).arg(uvOuter).arg(uvInner),bandShot);

    // This inspection uses the closure of the operation just performed.
    // The sleeve/jacket/conductor axis is obtained independently of the
    // tool guide; using the latter could hide a misplaced pair of jaws.
    const auto inspectWire = [&](const QString& stage, const QString& file) {
        const bool seat = clickItem("wkInspect") && scene->property("closedWireView").toBool();
        waitRenderedFrames(win,3);
        const auto wire = positionOf("wkConductor");
        const auto jacket = positionOf("wkJacket");
        const double r = prop("wkConductor","diameter").toDouble()*.5;
        const double padTop=positionOf("wkContactJ1").y()+prop("wkContactJ1","dy").toDouble()*.5;
        const auto sleeve = surface("wkSleeve");
        double sleeveMax = 0.;
        if (stage == "crimp") {
            for (const auto& q:sleeve.points)
                sleeveMax = std::max(sleeveMax,std::hypot(double(q.y()-wire.y()),double(q.z()-wire.z())));
        }
        const bool die = stage=="crimp", shear = stage=="flush";
        const double goal = die ? sleeveMax : shear ? 0. : r+.015;
        const double datum = die ? positionOf("wkBarrel").x() : shear
            ? wire.x()+prop("wkConductor","dy").toDouble()*.5
            : jacket.x()+prop("wkJacket","dy").toDouble()*.5;
        int fitted=0;
        double minRadius=1.e6, maxRadius=0., planeError=0., minYAboveOrigin=1.e6;
        for (int side : {-1,1}) {
            const auto lip=surface(side<0 ? "wkJawLeft" : "wkJawRight");
            const auto body=surface(side<0 ? "wkBlankLeft" : "wkBlankRight");
            if (!lip.available() || !body.available()) continue;
            double radius=1.e6, low=1.e6, high=-1.e6, nearFace=1.e6;
            for (const auto* part : {&lip,&body}) {
                for (const auto& p:part->points) {
                    low=std::min(low,double(p.x())); high=std::max(high,double(p.x()));
                    minYAboveOrigin=std::min(minYAboveOrigin,double(p.y()));
                    nearFace=std::min(nearFace,side*double(p.z()-wire.z()));
                }
                // Each YZ triangle stays on its own side of the centre
                // plane. The closest point is therefore on a polygon
                // edge, not necessarily one of its two vertices.
                for (size_t j=0;j<part->indices.size();++j) {
                    const auto a=part->points[part->indices[j]]-wire;
                    const auto b=part->points[part->indices[j-j%3+(j+1)%3]]-wire;
                    const double dy=b.y()-a.y(), dz=b.z()-a.z();
                    const double norm=dy*dy+dz*dz;
                    const double t=norm>0 ? std::clamp(-(a.y()*dy+a.z()*dz)/norm,0.,1.) : 0.;
                    radius=std::min(radius,std::hypot(a.y()+dy*t,a.z()+dz*t));
                }
            }
            minRadius=std::min(radius,minRadius);
            maxRadius=std::max(radius,maxRadius);
            const double error=std::abs((die ? (low+high)*.5 : low)-datum);
            planeError=std::max(planeError,error);
            if (error<.001 && nearFace>-.001 && std::abs(radius-goal)<.001 &&
                high-low>.3 && (die ? high-low<2. : high-low<1.)) ++fitted;
        }
        const auto shot=seat ? snap(file) : QString{};
        const bool released=clickItem("wkInspect") && !scene->property("closedWireView").toBool()
            && !scene->property("inspecting").toBool();
        addCheck("wk_jaw_"+stage,seat && released && !shot.isEmpty() && fitted==2 && unchangedBench()
            && std::abs(padTop-.95)<.001 && minYAboveOrigin>padTop+.05 && std::abs(r-.322)<.001 && (!die || std::abs(sleeveMax-.625)<.001),
            QString("2-sided mesh: fitted=%1, radial=%2..%3, goal=%4, plane error=%5, clearance over pad plane=%6 mm")
            .arg(fitted).arg(minRadius).arg(maxRadius).arg(goal).arg(planeError).arg(minYAboveOrigin-padTop),shot);
    };

    const bool trim = choose("tool_flush_cutter") && prop("wkJacket","dy").toInt() == 30 && pick()
        && prop("wkConductor","dy").toInt() == 24 && prop("wkJacket","dy").toInt() == 24;
    addCheck("wk_tool_flush_cutter", trim, detail());
    inspectWire("flush","02a_cut_seat.png");
    const bool strip = choose("tool_wire_stripper") && pick()
        && prop("wkConductor","dy").toInt() == 24 && prop("wkJacket","dy").toInt() == 19;
    addCheck("wk_tool_wire_stripper", strip, detail(), snap("02_wire.png"));
    inspectWire("strip","02b_strip_seat.png");
    const auto initialBarrel = positionOf("wkBarrel");
    const bool crimp = choose("tool_crimper") && pick() && value("crimped").toBool()
        && std::abs(positionOf("wkBarrel").z()-initialBarrel.z()-9) < .01
        && std::abs(prop("wkSleeve","diameter").toDouble()-1.25) < .01;
    addCheck("wk_tool_crimper", crimp, detail());
    inspectWire("crimp","02c_crimp_seat.png");
    const bool open = continuity() && value("reading").toString()=="OL" && !value("continuity").toBool();
    addCheck("wk_open_lead", open, detail());
    const bool cold = choose("tool_soldering_iron") && coupon->setProperty("setpoint",180) && pick(false)
        && !prop("wkFillet","visible").toBool() && !value("soldered").toBool()
        && value("jointC").toDouble() > 23 && value("jointC").toDouble() < 217;
    addCheck("wk_cold_joint", cold, detail());
    const bool solder = coupon->setProperty("setpoint",330) && profilePick(true)
        && prop("wkFillet","visible").toBool() && value("soldered").toBool() && value("fluxMask").toInt()==1
        && value("jointC").toDouble() >= 217;
    addCheck("wk_tool_soldering_iron", solder, detail());
    const double expectedOhms = .00001724*(24/.326 + 43/.07) + .010 +
        .008*(1 + .0039*(value("jointC").toDouble() - 23)) + .070;
    const bool closed = continuity() && value("continuity").toBool() && value("probeAmps").toDouble() == .001
        && std::abs(value("pathOhms").toDouble() - expectedOhms) < 1.e-7;
    addCheck("wk_tool_continuity_probe", open && closed, detail(), snap("03_continuity.png"));
    // Inspect the actual indexed metal on the isolated teaching coupon.
    // Test against each pad's top face, independent of the probe pose math.
    waitRenderedFrames(win,3);
    const auto probeFit = [&](const char* pin, const char* pad, const char* boot, int side) {
        const auto needle = surface(pin), jacket = surface(boot);
        const float halfHeight = .5f * prop(pad,"dy").toFloat();
        const auto target = positionOf(pad) + QVector3D(0,halfHeight,0);
        if (!needle.available() || !jacket.available() || halfHeight <= 0)
            return std::make_pair(1.e5f,0.f);
        QVector3D lowest = needle.points[needle.indices.front()];
        for (const auto index : needle.indices) {
            const auto& p = needle.points[index];
            if (p.y() < lowest.y()) lowest = p;
        }
        float reach = 0;
        for (const auto index : jacket.indices)
            reach = std::max(reach, float(side) * (jacket.points[index].x() - target.x()));
        return std::make_pair((lowest-target).length(),reach);
    };
    const auto redFit = probeFit("wkProbeANeedle", "wkPadA", "wkProbeALead", -1);
    const auto blackFit = probeFit("wkProbeBNeedle", "wkPadB", "wkProbeBLead", 1);
    const bool inspectA = closed && clickItem("wkInspect") && scene->property("inspecting").toBool();
    waitRenderedFrames(win,3);
    const auto seatPhoto = inspectA ? snap("03a_probe_contact.png") : QString{};
    const bool probeViewBack = inspectA && clickItem("wkInspect") && !scene->property("inspecting").toBool();
    addCheck("wk_probe_seating", probeViewBack && !seatPhoto.isEmpty() && unchangedBench()
             && redFit.first < .001f && blackFit.first < .001f
             && redFit.second > 65.f && blackFit.second > 65.f
             && value("probeCount").toInt()==2 && value("continuity").toBool(),
             QString("Indexed tip to centre of pad top A/B = %1 / %2 mm; outward lead span = %3 / %4 mm")
                 .arg(redFit.first).arg(blackFit.first).arg(redFit.second).arg(blackFit.second),seatPhoto);
    const auto hotReading = value("reading").toString();
    const bool coldReading = clickItem("wkCool") && value("reading").toString()!=hotReading &&
        value("feedback").toString().startsWith(value("reading").toString()) &&
        value("continuity").toBool() && value("probeCount").toInt()==2;
    addCheck("wk_live_meter", coldReading, detail());
    // Validate the actual three entries of the textured screen while
    // visible. The full-size overlay is checked independently below.
    int readoutRows=0;
    double maxIrMiss=0.;
    const auto thermalDisplay = [&](bool covered, bool detached, const QString& name) {
        const bool front=clickItem("wkInspect") && scene->property("inspecting").toBool();
        waitRenderedFrames(win,3);
        // Test the principal optical axis against the J1 centre in
        // world space, independently of the overlay reticle.
        const auto origin=positionOf("wkHead_tool_thermal_cam");
        const auto ray=prop("wkHead_tool_thermal_cam","sceneRotation")
            .value<QQuaternion>().rotatedVector(QVector3D(0,-1,0));
        const auto aim=positionOf("wkContactJ1")-origin;
        const auto distance=QVector3D::dotProduct(aim,ray);
        const auto miss=(aim-ray*distance).length();
        maxIrMiss=std::max(maxIrMiss,double(miss));
        // A texture's sourceItem lives in a separate 2D hierarchy.
        // Walk the live visual children, not QObject ownership in win.
        const auto* displayRoot=prop("wkIRFace","display").value<QQuickItem*>();
        const auto panelItem=[](const auto& self, const QQuickItem* parent, const QString& key) -> const QQuickItem* {
            if (!parent || parent->objectName()==key) return parent;
            for (const auto* child : parent->childItems())
                if (const auto* match=self(self,child,key)) return match;
            return nullptr;
        };
        int hits=0;
        for (int i=0; i<3; ++i) {
            const bool exposed=i==0 || !covered || (i==2 && detached);
            const double temp=value(i==0 ? "jointC" : i==1 ? "bgaC" : "smdC").toDouble();
            const QString lead=i==0 ? "J1" : i==1 ? "BGA" : detached ? "R1*" : "R1";
            const QString expected=exposed ? QString::number(temp,'f',1) : QStringLiteral("--");
            const auto* label=panelItem(panelItem,displayRoot,"wkIRLine"+QString::number(i));
            const auto* swatch=panelItem(panelItem,displayRoot,"wkIRDot"+QString::number(i));
            if (!label || !swatch || label->width()+1.<label->implicitWidth() ||
                label->height()+1.<label->implicitHeight()) continue;
            const auto field=label->property("text").toString().simplified();
            const auto color=swatch->property("color").value<QColor>();
            const double w=std::clamp((temp-23.)/320.,0.,1.);
            const double hot=std::clamp((temp-343.)/157.,0.,1.);
            const auto display=exposed ? QColor::fromRgbF(float(std::min(1.,2*w+.1)),
                                            float(.28+.57*w*w+.15*hot),float(.88*(1-w)+.94*hot))
                                        : QColor("#465361");
            if (field==lead+" "+expected && color.isValid() &&
                std::abs(color.redF()-display.redF())<.005 &&
                std::abs(color.greenF()-display.greenF())<.005 &&
                std::abs(color.blueF()-display.blueF())<.005) ++hits;
        }
        const auto png=front ? snap(name) : QString{};
        const bool back=clickItem("wkInspect") && !scene->property("inspecting").toBool();
        readoutRows+=hits;
        return front && distance>0 && miss<.001 && hits==3 && back && !png.isEmpty() && unchangedBench();
    };

    // Restore a hot J1 by physically desoldering and soldering it again.
    const bool reheated = choose("tool_desolder_pump") && pick() && choose("tool_soldering_iron") && pick();
    const bool hotView=choose("tool_thermal_cam");
    const bool hotDisplay=hotView && thermalDisplay(false,false,"04b_ir_visor.png");
    const bool ir = reheated && hotView && pick() && value("infrared").toBool()
        && value("hottest").toDouble()==value("jointC").toDouble() && value("hottest").toDouble() > 217;
    addCheck("wk_tool_thermal_cam", ir, detail(), snap("04_ir.png"));
    const bool thermalOff = pick() && !value("infrared").toBool() && !prop("wkIrJ1","visible").toBool();
    addCheck("wk_ir_toggle", thermalOff, detail());
    const bool scope = choose("tool_microscope");
    const auto magnification = prop("wkOptics","horizontalMagnification").toDouble();
    const bool zoom = scope && magnification > 0 && pick() && value("zoom").toBool()
        && std::abs(prop("wkOptics","horizontalMagnification").toDouble() / magnification - 3.) < .001;
    addCheck("wk_tool_microscope", zoom, detail(), snap("05_microscope.png"));
    const bool pump = choose("tool_desolder_pump") && pick() && !value("soldered").toBool()
        && !prop("wkFillet","visible").toBool();
    const bool reopened = continuity() && value("reading").toString()=="OL" && value("probeAmps").toDouble()==0;
    addCheck("wk_tool_desolder_pump", pump && reopened, detail());

    const auto smd = positionOf("wkSmd");
    const bool lift = choose("tool_hot_air") && pick() && !value("smdInstalled").toBool()
        && (smd-positionOf("wkSmd")).length() > 10;
    const auto lifted = snap("06_smd.png");
    const bool trayView=choose("tool_thermal_cam");
    const bool trayDisplay=trayView && thermalDisplay(false,true,"06c_ir_bandeja.png");
    const bool detached = trayView && pick() && prop("wkR1Film","sampleIR").toBool() &&
        prop("wkIrR1","exposed").toBool() && value("feedback").toString().contains("bandeja") &&
        (prop("wkIrR1","world").value<QVector3D>()-positionOf("wkSmd")).length() < .01 &&
        std::abs(prop("wkIrR1","celsius").toDouble()-value("smdC").toDouble()) < .001;
    const auto inspectionIR = snap("06b_ir_detached.png");
    const auto r1BeforeCooling = value("smdC").toDouble();
    const bool cooledIR = clickItem("wkCool") && value("infrared").toBool() &&
        std::abs(value("smdC").toDouble()-(23+(r1BeforeCooling-23)*std::exp(-60./13.))) < .001 &&
        value("feedback").toString().contains(QString::number(value("smdC").toDouble(),'f',1));
    addCheck("wk_ir_detached", detached && cooledIR, detail(), inspectionIR);
    const bool seat = choose("tool_hot_air") && pick() && value("smdInstalled").toBool() && (smd-positionOf("wkSmd")).length() < .01;
    addCheck("wk_tool_hot_air", lift && seat && value("fluxMask").toInt()==3, detail(), lifted);
    // Read all 16 contact flats in both states. Positions are in mm,
    // and volume is the integral over the actual indexed triangle soup.
    int seatedBalls=0;
    double maxVolumeError=0., maxContactError=0.;
    const auto inspectBga=[&](bool melted) {
        waitRenderedFrames(win,2);
        const auto copper=surface("wkCopper");
        const auto sub=surface("wkBgaSubstrate"), top=surface("wkBga");
        if (!copper.available() || !sub.available() || !top.available()) return false;
        const auto [low, high]=limitsY(sub);
        if (std::abs(high-limitsY(top).first)>.001f) return false;
        const double reference=std::acos(-1.)*2.1*(2*.95*.95+.18*.18)/3.;
        const double contactRadius=melted ? .68 : .18;
        for (int i=0;i<16;++i) {
            const double x=5+(i%4-1.5)*3, z=-9+(i/4-1.5)*3;
            const auto ball=surface(QString("wkBall%1").arg(i));
            if (!ball.available()) continue;
            const auto [base,cap]=limitsY(ball);
            int pads=0, flats[2]={};
            double mismatch=std::abs(double(cap-low));
            for (const auto& p:copper.points) {
                if (std::abs(std::abs(p.x()-x)-.78)>.001 || std::abs(std::abs(p.z()-z)-.78)>.001) continue;
                ++pads;
                mismatch=std::max(mismatch,std::abs(double(base-p.y())));
            }
            for (const auto& p:ball.points) {
                const auto radius=std::hypot(p.x()-x,p.z()-z);
                if (std::abs(radius-contactRadius)>.001) continue;
                if (std::abs(p.y()-base)<.001) ++flats[0];
                if (std::abs(p.y()-cap)<.001) ++flats[1];
            }
            const double volError=std::abs(ball.volume()-reference);
            maxVolumeError=std::max(maxVolumeError,volError);
            maxContactError=std::max(maxContactError,mismatch);
            if (pads>=4 && flats[0]>=16 && flats[1]>=16 && mismatch<.001 &&
                std::abs((cap-base)-(melted ? 1.25 : 2.1))<.001 && volError<.0001)
                ++seatedBalls;
        }
        return seatedBalls==(melted ? 32 : 16);
    };
    const bool beforeHeat=inspectBga(false);

    const auto bga = positionOf("wkBga");
    const bool reflow = choose("tool_bga_rework") && pick() && value("reflowed").toBool()
        && value("bgaC").toDouble() >= 217 && std::abs(bga.y()-positionOf("wkBga").y()-.85) < .01;
    addCheck("wk_tool_bga_rework", reflow && value("fluxMask").toInt()==7, detail(), snap("07_bga.png"));
    const bool afterHeat=inspectBga(true);
    const bool seePads=clickItem("wkInspect") && scene->property("elevation").toDouble()<12;
    waitRenderedFrames(win,3);
    const auto padShot=snap("07b_bga_seats.png");
    const bool leavePads=clickItem("wkInspect") && !scene->property("inspecting").toBool();
    addCheck("wk_bga_rendered_datums",beforeHeat && afterHeat && seePads && leavePads &&
             !padShot.isEmpty() && unchangedBench(),
             QString("%1/32 indexed balls in two states; worst seating error=%2 mm; volume error=%3 mm^3")
                .arg(seatedBalls).arg(maxContactError).arg(maxVolumeError),padShot);
    const bool hotBath = choose("tool_ultrasonic_cleaner") && pick(false) && value("fluxMask").toInt()==7;
    const bool cooled = clickItem("wkCool") && value("hottest").toDouble() < 60;
    const auto t0 = value("timeSec").toDouble();
    const bool clean = cooled && pick() && value("fluxMask").toInt()==0
        && std::abs(value("timeSec").toDouble()-t0-90) < .001;
    addCheck("wk_tool_ultrasonic_cleaner", hotBath && clean, detail(), snap("08_wash.png"));

    const auto sample = bridge.workshopSampleHex();
    const auto invalid = QString(sample).replace("E8\n","E9\n");
    const bool failWrite = choose("tool_programmer") && coupon->setProperty("hexText", invalid)
        && pick(false) && value("flash").toString().isEmpty() && value("programmedBytes").toInt()==0;
    const bool program = clickItem("wkSample") && value("hexText").toString()==sample
        && profilePick(false) && value("verified").toBool() && value("programmedBytes").toInt()==4;
    const QString bytes = value("flash").toString();
    const bool readback = bytes.size()==2048 && bytes.startsWith("34127856")
        && bridge.workshopVerifyHex(sample,bytes) && !bridge.workshopVerifyHex(sample,QString(bytes).replace(0,2,"FF"));
    addCheck("wk_tool_programmer", failWrite && program && readback, detail(), snap("09_programmer.png"));
    // Quantify seating in the rendered local fixture, in millimetres.
    // This is a geometry test, not a torque or electrical contact model.
    const auto screw = positionOf("wkScrew");
    int matchedSectors=0;
    double minFlank=1.e6, maxFlank=0., baseGap=1.e6, lidGap=1.e6, threadGap=-1.;
    const auto inspectDrive=[&](bool tight) {
        waitRenderedFrames(win,3);
        const auto cap=surface("wkScrew"), bit=surface("driverCrossPoint");
        const auto centre=positionOf("wkScrew");
        if (!cap.available() || !bit.available() || std::hypot(centre.x()-screw.x(),centre.z()-screw.z())>.001)
            return false;
        const auto radial=[&](const QVector3D& p) {
            return QVector3D(p.x()-centre.x(),0,p.z()-centre.z());
        };
        // The floor and the tip must not interpenetrate. Matching every
        // flute on the same polar ray catches an off-axis bit or bad spin.
        double floorHeight=-1.e6;
        for (const auto& p:cap.points)
            if (radial(p).length()<.001f) floorHeight=std::max(floorHeight,double(p.y()));
        baseGap=limitsY(bit).first-floorHeight;
        const int start=matchedSectors;
        for (const auto& p:bit.points) {
            if (std::abs(p.y()-centre.y()-.59)>.001) continue;
            const auto radius=radial(p);
            if (radius.length()<.295f || radius.length()>.831f) return false;
            for (const auto& q:cap.points) {
                if (std::abs(q.y()-centre.y()-.59)>.001) continue;
                const auto wall=radial(q);
                if (QVector3D::dotProduct(wall.normalized(),radius.normalized())<.99999f) continue;
                const double clearance=wall.length()-radius.length();
                minFlank=std::min(minFlank,clearance);
                maxFlank=std::max(maxFlank,clearance);
                ++matchedSectors;
                break;
            }
        }
        if (matchedSectors-start<24 || std::abs(baseGap-.04)>.001 ||
            minFlank<.039 || maxFlank>.051) return false;
        const auto lid=surface("wkLidBore");
        if (!tight) return !prop("wkCover","visible").toBool() && (centre-screw).length()<.001;
        const auto thread=surface("wkThread");
        if (!lid.available() || !thread.available()) return false;
        lidGap=limitsY(cap).first-limitsY(lid).second;
        double bore=1.e6, crest=0.;
        for (const auto& p:thread.points) crest=std::max(crest,double(radial(p).length()));
        // Use the nearest edge of the polygonal bore, not just its
        // vertex radius. All triangle interiors outside the empty axis
        // meet their minimum distance on the projected edge boundary.
        for (size_t j=0;j<lid.indices.size();++j) {
            const auto a=radial(lid.points[lid.indices[j]]);
            const auto b=radial(lid.points[lid.indices[j-j%3+(j+1)%3]]);
            const auto v=b-a;
            const auto fraction=v.lengthSquared()>0
                ? std::clamp(-QVector3D::dotProduct(a,v)/v.lengthSquared(),0.f,1.f) : 0.f;
            bore=std::min(bore,double((a+fraction*v).length()));
        }
        threadGap=bore-crest;
        return std::abs(lidGap)<.001 && std::abs(crest-1.28)<.002 &&
               threadGap>.1 && threadGap<.151;
    };
    const bool inspectOpen=choose("tool_screwdriver_kit") && clickItem("wkInspect") && inspectDrive(false);
    const auto openDrive=snap("10a_drive_open.png");
    const bool tightening=pick() && value("fastened").toBool();
    pumpEventsMs(1260);
    const bool inspectSeated=inspectDrive(true);
    const auto seatedDrive=snap("10c_drive_seated.png");
    const bool fixed=tightening && prop("wkCover","visible").toBool() &&
        std::abs(screw.y()-positionOf("wkScrew").y()-2.95)<.01 && clickItem("wkInspect");
    const auto cover = snap("10_cover.png");
    const bool lidView=choose("tool_thermal_cam");
    const bool lidDisplay=lidView && thermalDisplay(true,false,"10d_ir_mascara.png");
    const bool hidden = lidView && pick() && !prop("wkR1Film","sampleIR").toBool()
        && !prop("wkBga","sampleIR").toBool() && !prop("wkIrBga","exposed").toBool()
        && !prop("wkIrR1","exposed").toBool() && prop("wkIrJ1","exposed").toBool()
        && value("feedback").toString().contains("cubiert");
    addCheck("wk_ir_lid", hidden, detail(), snap("10b_ir_lid.png"));
    addCheck("wk_ir_display",hotDisplay && trayDisplay && lidDisplay && readoutRows==9,
        QString("Actual LCD rows (J1 hot, R1 detached, cover shut): %1/9; worst optical axis error=%2 mm")
            .arg(readoutRows).arg(maxIrMiss));
    const bool locked = choose("tool_programmer") && pick(false) && value("flash").toString()==bytes;
    const bool loosened=choose("tool_screwdriver_kit") && pick() && !value("fastened").toBool();
    pumpEventsMs(1260);
    const bool returned=clickItem("wkInspect") && inspectDrive(false);
    const bool released=loosened && !prop("wkCover","visible").toBool() &&
        (screw-positionOf("wkScrew")).length()<.01;
    addCheck("wk_tool_screwdriver_kit", fixed && locked && released, detail(), cover);
    addCheck("wk_drive_rendered_datums", inspectOpen && inspectSeated && returned && released
        && !openDrive.isEmpty() && !seatedDrive.isEmpty() && unchangedBench(),
        QString("Open/seated/returned=%1/%2/%3; %4 matched sectors; flank=%5..%6, floor=%7, lid=%8, bore clearance=%9 mm")
            .arg(inspectOpen).arg(inspectSeated).arg(returned).arg(matchedSectors)
            .arg(minFlank).arg(maxFlank).arg(baseGap).arg(lidGap).arg(threadGap),seatedDrive);
    const bool pristine = clickItem("workshopReset") && value("operations").toInt()==0
        && value("lengthMm").toInt()==30 && value("flash").toString().isEmpty() && !value("grounded").toBool()
        && !value("reflowed").toBool() && value("timeSec").toDouble()==0;
    const bool exited = clickItem("workshopClose");
    waitRenderedFrames(win, 3);
    addCheck("wk_isolated", pristine && exited && !win->findChild<QObject*>("workshopScene") &&
        !win->findChild<QObject*>("workshopCoupon") && unchangedBench(),
        "Reset, unload, original serialized circuit, meshes and undo/redo availability");
}
