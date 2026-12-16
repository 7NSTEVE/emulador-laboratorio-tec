// --ui-test DIR --package-only [--package-media].
// The filter is test input. Selection, orbit, zoom and close use real Qt
// events delivered to this hidden window only, never the Windows desktop.
const bool media=cliArgs.contains("--package-media");
const auto bench=lab::benchStateToJson(bridge.state());
const auto meshes=bridge.dynamicMeshes();
const bool undo=bridge.canUndo(),redo=bridge.canRedo();
const auto pristine=[&] {
    return lab::benchStateToJson(bridge.state())==bench && bridge.dynamicMeshes()==meshes
        && bridge.canUndo()==undo && bridge.canRedo()==redo;
};
const auto findVisible=[&](const QString& name)->QQuickItem* {
    QList<QQuickItem*> queue{win->contentItem()};
    while(!queue.isEmpty()) {
        auto* it=queue.takeLast();
        if(it->isVisible() && it->objectName()==name)return it;
        queue.append(it->childItems());
    }
    return nullptr;
};
const auto key=[&](int value) {
    QKeyEvent down(QEvent::KeyPress,value,Qt::NoModifier);
    QCoreApplication::sendEvent(win,&down);
    QKeyEvent up(QEvent::KeyRelease,value,Qt::NoModifier);
    QCoreApplication::sendEvent(win,&up);
    pumpEventsMs(45);
};
const auto prop=[&](const char* property){
    auto* v=findVisible("packageViewer");
    return v?v->property(property):QVariant{};
};
const auto shortcuts=[&] {return win->property("benchShortcuts").toBool();};
const auto* timer=win->findChild<QObject*>("arduinoTimer");
const auto ticking=[&] {return timer&&timer->property("running").toBool();};
const bool initialShortcuts=shortcuts(),initialClock=ticking();
// Compare pixels on the actual viewport, not merely a successful callback.
// Ignore the outline caption at the top and the scale at lower left.
auto rendered=[&](const QString& path,QString& detail) {
    QImage image(path);
    auto* scene=findVisible("packageScene");
    if(image.isNull() || !scene || scene->width()<100 || scene->height()<80)return false;
    const QPointF top=scene->mapToScene(QPointF(0,0));
    const double dx=double(image.width())/win->width(),dy=double(image.height())/win->height();
    const QRect box(qRound(top.x()*dx),qRound(top.y()*dy),qRound(scene->width()*dx),qRound(scene->height()*dy));
    if(!image.rect().contains(box))return false;
    const QColor bg=image.pixelColor(box.right()-4,box.center().y());
    int count=0,changed=0,low=255,high=0;
    for(int y=box.height()/10;y<9*box.height()/10;y+=2)
        for(int x=box.width()/12;x<11*box.width()/12;x+=2) {
            const auto rgb=image.pixelColor(box.x()+x,box.y()+y);
            ++count;
            if(qAbs(rgb.red()-bg.red())+qAbs(rgb.green()-bg.green())+qAbs(rgb.blue()-bg.blue())<34)continue;
            ++changed;
            const int gray=qGray(rgb.rgb());
            low=std::min(low,gray);high=std::max(high,gray);
        }
    detail=QString("viewport %1x%2, contrast %3, changed samples %4/%5")
             .arg(box.width()).arg(box.height()).arg(high-low).arg(changed).arg(count);
    return changed>count/25 && changed<count*96/100 && high-low>32;
};
// Read all eight terminal silhouettes and the moulded pin 1 indicator
// independently of QML status. Coordinates are millimetres on a top view.
const auto checkSoic=[&](const QString& path,QString& detail) {
    const QImage frame(path);
    auto* scene=findVisible("packageScene");
    if(frame.isNull()||!scene||win->width()<1||win->height()<1)return false;
    const auto tl=scene->mapToScene(QPointF(0,0));
    const double dx=double(frame.width())/win->width(),dy=double(frame.height())/win->height();
    const QRectF view(tl.x()*dx,tl.y()*dy,scene->width()*dx,scene->height()*dy);
    if(!QRectF(frame.rect()).contains(view)||view.width()<100||view.height()<88)return false;
    // Same reference field as the top-view lens, independent of CAD bounds.
    const double ppm=.77*std::min(view.width()/4.9,view.height()/6.);
    const int cx=qRound(view.center().x()),cy=qRound(view.center().y());
    const auto bg=frame.pixelColor(qRound(view.right())-5,cy);
    auto contains=[&](int x,int y) {
        const auto c=frame.pixelColor(x,y);
        return qAbs(c.red()-bg.red())+qAbs(c.green()-bg.green())+qAbs(c.blue()-bg.blue())>34;
    };
    double pitchError=0,widthError=0,originError=0;
    int legs=0;
    for(int sign:{-1,1}) {
        const int y=cy+qRound(2.84*ppm)*sign;
        const int half=qRound(2.29*ppm);
        int last=0,prior=0,count=0;
        for(int x=cx-half;x<=cx+half;x++) {
            if(contains(x,y)) {
                if(!last)last=x;
            } else if(last) {
                const int center=(last+x)/2;
                const double target=cx+(count-1.5)*1.27*ppm;
                originError=std::max(originError,std::abs(center-target));
                widthError=std::max(widthError,std::abs(x-last-.41*ppm));
                if(prior)pitchError=std::max(pitchError,std::abs(center-prior-1.27*ppm));
                last=0;prior=center;++count;
            }
        }
        legs+=count;
    }
    const auto grey=[&](double x,double z) {
        int sum=0,n=0;
        const int cx1=cx+qRound(x*ppm),cy1=cy+qRound(z*ppm);
        const int r=qRound(.10*ppm);
        for(int u=-r;u<=r;u++)for(int v=-r;v<=r;v++) {
            sum+=qGray(frame.pixel(cx1+u,cy1+v));++n;
        }
        return double(sum)/n;
    };
    // +Z projects down. Test all four corners to catch either reflection.
    const double light=grey(-1.61017,1.11017);
    const double maxDark=std::max({grey(1.61017,1.11017),grey(-1.61017,-1.11017),grey(1.61017,-1.11017)});
    detail=QString("SOIC-8: %1 tips, %2 px/mm; pitch, width and centre worst error %3, %4, %5 px; pin 1 contrast %6")
        .arg(legs).arg(ppm).arg(pitchError).arg(widthError).arg(originError).arg(light-maxDark);
    return legs==8 && pitchError<=2.5 && widthError<=3 && originError<=2.5 && light-maxDark>30;
};
const bool opened=clickItem("btnLabsPanel");
waitRenderedFrames(win,2);
const bool tab=clickItem("catalogTab");
waitRenderedFrames(win,2);
auto* text=findVisible("catalogSearch");
addCheck("pkg_catalog",opened&&tab&&text&&timer&&initialShortcuts&&!initialClock,"Courses > catalog");
struct Row {const char* family; QStringList variants;};
const Row rows[]={
    {"ic_comp_inamp_audio",{"AD620","LM393","TDA2030A","INAMP_IC"}},
    {"ic_pll_dds_mux_ad633",{"CD4051B","AD9833","RF_IC"}},
    {"dig_ff_counters_msi_alu",{"74LS74A","74LS193","74LS245","MSI_IC"}},
    {"mcu_stm32_esp32_rp2040_pic_fpga",{"MCU_BOARD","FPGA"}},
    {"cpu_riscv_rv32im",{"RISCV"}},
    {"mem_eeprom_sram_flash_dram",{"MEM_IC"}},
    {"bio_ecg_ppg_educational",{"ECG_MOD"}},
    {"ctrl_robotics_plc_trms",{"PLC_MOD"}},
    {"vlsi_cmos_pdk_stdcell",{"VLSI_DIE"}},
    {"cad_enclosure_f3d_stl",{"HEATSINK"}},
    {"inst_advanced_vna_spec_logic_fluke",{"VINST_POD"}},
    {"rf_telecom_em_2d",{"RF_MOD"}},
    {"pcb_fab_repair_tools",{"PCB_COUPON"}},
    {"phys_general_ii_iii_bench",{"PHYS_RIG"}}
};

bool first=true;
for(const auto& row:rows) {
    if(!text)break;
    const QString family=QString::fromLatin1(row.family);
    text->setProperty("text",family);
    waitRenderedFrames(win,2);
    const QString trigger="viewPackage_"+family;
    // Put a clipped result in view on short screens. A positioning scroll,
    // not a direct call to open(): the pointer must still hit the real button.
    if(auto *button=findVisible(trigger)) {
        for(auto *p=button->parentItem();p;p=p->parentItem()) {
            if(!p->property("contentY").isValid()||!p->property("contentHeight").isValid())continue;
            const auto y=p->mapFromScene(itemCenter(trigger)).y();
            const auto h=p->height(),limit=std::max(0.,p->property("contentHeight").toDouble()-h);
            if(y<button->height()/2||y>h-button->height()/2) {
                p->setProperty("contentY",std::clamp(p->property("contentY").toDouble()+y-h*.5,0.,limit));
                waitRenderedFrames(win,2);
            }
            break;
        }
    }
    const bool launch=clickItem(trigger);
    waitRenderedFrames(win,3);
    const bool ready=launch&&!shortcuts()&&!ticking()&&findVisible("packageViewer")
        &&bridge.v4PackageOptions(family).size()==row.variants.size();
    addCheck("pkg_open_"+family,ready,prop("code").toString());
    if(!ready)break;
    for(int i=0;i<row.variants.size();++i) {
        if(i>0) {
            // Use the keyboard on the actual ComboBox, do not directly
            // assign currentIndex or the selected geometry.
            auto* box=findVisible("packageChoice");
            if(box) {
                box->forceActiveFocus(Qt::TabFocusReason);
                key(Qt::Key_Down);
            }
        }
        waitRenderedFrames(win,3);
        const QString wanted=row.variants[i],code=prop("code").toString();
        const bool selected=code==wanted && prop("selected").toInt()==i && prop("layerCount").toInt()>=2;
        QString picture,metric="selection and model layers";
        bool visible=true;
        if(selected && (first||media)) {
            picture=snap("vista_"+code+".png");
            visible=rendered(picture,metric);
        }
        addCheck("pkg_model_"+wanted,selected&&visible&&pristine(),code+" "+metric,picture);
        if(first) {
            const auto pt=itemCenter("packageOrbit");
            const double yaw=prop("yaw").toDouble();
            sendQtMouseDrag(win,pt,pt+QPointF(56,21));
            const bool orbit=std::abs(yaw-prop("yaw").toDouble())>5;
            sendQtMouseWheel(win,pt,120);
            const bool enlarged=prop("zoomRatio").toDouble()>1.01;
            key(Qt::Key_Home);
            addCheck("pkg_drag_zoom_home",orbit&&enlarged&&prop("zoomRatio").toDouble()==1
                     &&prop("yaw").toDouble()==yaw,"drag · wheel · Home");
            key(Qt::Key_Right);
            const bool moved=prop("yaw").toDouble()==yaw+10;
            const bool minus=clickItem("packageMinus")&&prop("zoomRatio").toDouble()<1;
            const bool plus=clickItem("packagePlus")&&std::abs(prop("zoomRatio").toDouble()-1)<.001;
            addCheck("pkg_arrows_zoom",moved&&minus&&plus,"keyboard and zoom buttons");
        }
        if(first || (media && selected && family.startsWith("ic_")) || (media && family.startsWith("dig_"))) {
            const bool top=clickItem("packageTop")&&prop("elevation").toDouble()==90;
            const auto plan=snap("planta_"+wanted+".png");
            const bool side=clickItem("packageSide")&&prop("elevation").toDouble()==0;
            const auto profile=snap("perfil_"+wanted+".png");
            const bool underside=clickItem("packageBottom")&&prop("elevation").toDouble()==-90;
            const auto base=snap("base_"+wanted+".png");
            const bool reset=clickItem("packageIso")&&prop("elevation").toDouble()==38;
            const bool different=QImage(plan)!=QImage(profile)&&QImage(base)!=QImage(plan);
            addCheck("pkg_views_"+wanted,top&&side&&underside&&reset&&different&&pristine(),
                     "different top, lead profile and underside; reset",profile);
        }
        if(wanted=="LM393") {
            // A missing asset must not earn a green CAD test by displaying
            // the parametric fallback, even if it has a similar silhouette.
            auto* viewer=findVisible("packageViewer");
            auto* loader=viewer?viewer->findChild<QObject*>("packageCadLoader"):nullptr;
            const auto path=QCoreApplication::applicationDirPath()+QStringLiteral("/data/catalog/packages/SOIC-8.glb");
            const bool imported=loader&&loader->property("source").toUrl()==QUrl::fromLocalFile(path)
                &&prop("cadReady").toBool()&&prop("visibleParametricLayers").toInt()==0;
            const bool top=clickItem("packageTop")&&prop("elevation").toDouble()==90;
            const auto plan=snap("cad_LM393DR.png");
            QString evidence;
            const bool measured=checkSoic(plan,evidence);
            addCheck("pkg_cad_soic8",selected&&imported&&top&&measured&&pristine(),
                prop("sourceLabel").toString()+"; "+evidence,plan);
            // Empty URL, just as when either the GLB or credit fails SHA.
            // Only the transient test scene is changed. No file is removed.
            const bool empty=imported&&loader->setProperty("source",QUrl{});
            waitRenderedFrames(win,3);
            const auto alt=snap("parametrico_LM393.png");
            QString note;
            const bool fallback=empty&&!prop("cadReady").toBool()
                &&prop("visibleParametricLayers").toInt()>=2&&rendered(alt,note)
                &&prop("sourceLabel").toString().contains("paramétrico");
            addCheck("pkg_cad_fallback",fallback&&pristine(),note,alt);
            if(imported) loader->setProperty("source",QUrl::fromLocalFile(path));
            waitRenderedFrames(win,3);
            addCheck("pkg_cad_restored",prop("cadReady").toBool()&&clickItem("packageIso")&&pristine(),
                     prop("sourceLabel").toString());
        }
        first=false;
    }
    if(family=="ic_comp_inamp_audio")key(Qt::Key_Escape);
    else clickItem("packageClose");
    pumpEventsMs(180);
    auto* back=findVisible(trigger);
    addCheck("pkg_closed_"+family,back && back->hasFocus() && !findVisible("packageViewer")
             && shortcuts() && !ticking() && pristine(),"focus, shortcuts, timer, scene and history");
    if(!media)break;
}
// The catalogue and the Arduino panel are mutually exclusive. Simulate the
// normal transition after close and verify the previous timer can still run.
const bool stopped=!ticking();
win->setProperty("arduinoPanelOpen",true);
win->setProperty("arduinoAutoRun",true);
const bool resumed=ticking()&&shortcuts();
win->setProperty("arduinoAutoRun",false);
win->setProperty("arduinoPanelOpen",false);
addCheck("pkg_clock_after",stopped&&resumed&&!ticking()&&shortcuts(),"Arduino timer enabled and disabled after close");
