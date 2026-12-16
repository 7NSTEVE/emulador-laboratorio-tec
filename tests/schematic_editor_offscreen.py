"""Editor-only Qt 6.8.3 pointer/key regression. Test double, not the solver or lab_3d.exe."""
import os, copy, tempfile, pathlib
if not __debug__:
    raise RuntimeError("Las comprobaciones requieren python sin -O")
os.environ.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software",
                  QML_DISABLE_DISK_CACHE="1", QT_QUICK_CONTROLS_STYLE="Basic")
here = pathlib.Path(__file__).resolve().parent
qml_root = here if (here/"SchematicEditor.qml").is_file() else here.parent/"src"/"lab_3d"/"qml"
assert (qml_root/"SchematicEditor.qml").is_file(), qml_root
from PySide6.QtCore import QObject, Property, Slot, Signal, QUrl, QPointF, QPoint, Qt, qInstallMessageHandler
from PySide6.QtGui import QGuiApplication
from PySide6.QtQuick import QQuickWindow, QQuickItem
from PySide6.QtTest import QTest
from PySide6.QtQml import QQmlApplicationEngine, QQmlProperty
messages = []
def trace(t,c,m):
    messages.append(m)
    print("Qt:",m,flush=True)
qInstallMessageHandler(trace)
app=QGuiApplication([])
class Bank(QObject):
    stateChanged=Signal()
    revision=10
    stack=[]
    read=[]
    writes=0
    previews=0
    used=''
    occupied=False
    @Property(str,notify=stateChanged)
    def schematicBenchRevision(self): return str(self.revision)
    @Property(bool,notify=stateChanged)
    def canUndo(self): return len(self.stack)>0
    def touch(self):
        self.revision+=1
        self.stateChanged.emit()
    @Slot('QVariantMap',result='QVariantMap')
    def previewSchematicBuild(self,doc):
        self.read.append(copy.deepcopy(doc))
        self.previews+=1
        assert 'pins' in doc and 'elements' in doc and 'source' in doc
        if self.occupied or self.stack:
            return dict(ok=False,errors=[dict(code='bench_not_empty',message='Banco con piezas')])
        if len(doc['elements'])!=2 or doc['elements'][0]['kind']!='R':
            return dict(ok=False,errors=[dict(code='not_admitted',message='Este montaje no está admitido.')])
        p={(i['id'],i['pin']):i['net'] for i in doc['pins']}
        if 'C1' in {i['id'] for i in doc['elements'] if i['kind']=='CP'} and p['C1','a']==p['PSU_CH1_NEG','terminal']:
            return dict(ok=False,errors=[dict(code='polarity',message='Polaridad de C1 invertida.')])
        # Test double: fake allocations are only labels, NOT a 3D solver.
        assignments=[dict(id=v['id'],pin=v['pin'],hole='H:1:'+str(5*i)) for i,v in enumerate(doc['pins']) if v['pin']!='terminal']
        jumpers=[dict(**{'from':v['id'],'to':'H:0:'+str(5*i),'color':'blue'}) for i,v in enumerate(doc['pins']) if v['pin']=='terminal']
        self.used='P'+str(self.revision)+'_'+str(self.previews)
        return dict(ok=True,summary='Prueba: topología y polaridad. Sin validación de potencia ni transitorios.',assignments=assignments,jumpers=jumpers,previewToken=self.used)
    @Slot('QVariantMap',str,result='QVariantMap')
    def applySchematicBuild(self,doc,token):
        self.writes+=1
        if self.used!=token or not token or self.read[-1]!=doc:
            return dict(ok=False,errors=[dict(code='stale_preview',message='No autorizado')])
        self.used=''
        self.stack.append(doc)
        self.touch()
        return dict(ok=True)
    @Slot()
    def undo(self):
        if self.stack: self.stack.pop()
        self.touch()
bank=Bank()
engine=QQmlApplicationEngine()
engine.rootContext().setContextProperty('myBank',bank)
engine.loadData(b'''import QtQuick
import QtQuick.Controls
ApplicationWindow {
    id:w; width:1280; height:720; visible:true
    Button { objectName:"showEd"; anchors.centerIn:parent; text: "Open"; onClicked:editor.open() }
    SchematicEditor { id:editor; bench:myBank; onRevealBoard:w.count++ }
    property int count:0
}
''', QUrl.fromLocalFile(str(qml_root/'Harness.qml')))
assert engine.rootObjects(), 'failed to instantiate'
w=engine.rootObjects()[0]
ed=w.findChild(QObject,'schematicEditor')
def flush(ms=15):
    app.processEvents()
    QTest.qWait(ms)
    app.processEvents()
outdir=tempfile.mkdtemp(prefix="qt-schematic-")
print("images:",outdir,flush=True)
def pix(name):
    flush(45)
    if not w.grabWindow().save(os.path.join(outdir,name+'.png')):raise AssertionError(name)
def fetch(obj,name):
    if obj.objectName()==name: return obj
    for c in obj.childItems():
        child=fetch(c,name)
        if child is not None: return child
def obj(name):
    it=fetch(w.contentItem(),name)
    assert it is not None,name
    return it
def center(name,u=.5,v=.5):
    it=obj(name)
    return it.mapToScene(QPointF(it.width()*u,it.height()*v)).toPoint()
def click(name,u=.5,v=.5):
    item=obj(name)
    assert item.isVisible(),name+' not visible'
    pt=center(name,u,v)
    assert 0<=pt.x()<w.width() and 0<=pt.y()<w.height(),(name,pt)
    QTest.mouseClick(w,Qt.LeftButton,Qt.NoModifier,pt)
    flush()
def drag(name,dx,dy):
    pt=center(name)
    QTest.mousePress(w,Qt.LeftButton,Qt.NoModifier,pt)
    for i in range(1,8):
        p=pt+QPoint(round(dx*i/7),round(dy*i/7))
        QTest.mouseMove(w,p,8)
    QTest.mouseRelease(w,Qt.LeftButton,Qt.NoModifier,p)
    flush()
def prop(name):
    val=ed.property(name)
    return val.toVariant() if hasattr(val,'toVariant') else val
def report(note):
    print(note, prop('message'), 'parts:',len(prop('parts')),'wires:',len(prop('wires')), 'ready:',prop('ready'),'preview:',bank.previews,'writes:',bank.writes,'undo:',prop('canRevert'),flush=True)
def add(kind,x,y): click('edPlace'+kind); click('edBoard',x,y)
def wire(start,end): click('edPin_'+start); click('edPin_'+end)
def circuit(kind='R',swap=False):
    assert not prop('parts') and not prop('wires')
    add('CH1',.13,.56); click('edTurn')
    add('R',.50,.22)
    add(kind,.87,.56); click('edTurn')
    branch='R2' if kind=='R' else 'C1'
    wire('CH1_a','R1_a')
    wire('R1_b',branch+('_b' if swap else '_a'))
    wire(branch+('_a' if swap else '_b'),'CH1_b')
    return branch
def val(name,text,enter=True):
    click(name)
    QTest.keyClick(w,Qt.Key_A,Qt.ControlModifier)
    for c in text: QTest.keyClick(w,c)
    if enter: QTest.keyClick(w,Qt.Key_Return)
    flush()
def check_doc(kind):
    d=bank.read[-1]
    id2='R2' if kind=='R' else 'C1'
    assert d['elements']==[dict(id='R1',kind='R',value=1000),dict(id=id2,kind=kind,value=1000 if kind=='R' else 1e-7)],d
    assert d['source']==dict(volts=5,limitAmps=.1),d
    p={(a['id'],a['pin']):a['net'] for a in d['pins']}
    assert len(p)==len(d['pins'])==6 and len(set(p.values()))==3,d
    assert p['PSU_CH1_POS','terminal']==p['R1','a'] and p['R1','b']==p[id2,'a'] and p[id2,'b']==p['PSU_CH1_NEG','terminal'],d
flush(110)
click('showEd'); flush(250)


def assert_note(text):
    assert prop('warning') and text in prop('message'),("'"+text+"' missing",prop('message'))
def reset():
    if prop('parts'):click('edNew')
    assert not prop('parts') and not prop('wires')
def reopen():
    assert not ed.property('visible')
    click('showEd')
    flush(180)
def disabled():
    assert not prop('ready') and not obj('edApply').isEnabled()
    before=bank.writes
    click('edApply')
    assert bank.writes==before
def apply_undo(k):
    assert prop('ready') and obj('edApply').isEnabled()
    check_doc(k)
    count=w.property('count')
    click('edApply');flush(210)
    assert len(bank.stack)==1 and w.property('count')==count+1 and prop('canRevert')
    reopen()
    disabled()
    click('edPreview')
    assert_note('ocupada')
    disabled()
    click('edUndoBoard')
    assert not bank.stack and not prop('canRevert')
    report("undo "+k)
assert not prop('parts') and not prop("wires")
pix('empty')
click('edPreview')
assert_note('CH1')
disabled()
click('edUnsupported')
assert_note('adaptador')
disabled()
assert bank.previews==0
pix('empty_advice')
circuit()
assert not bank.previews and not bank.writes
click('edPreview')
pix('divider_check')
report('divider')
check_doc('R')
assert prop('ready') and 'Prueba: topología' in obj('edDetails').property('text')
peak=bank.previews
bank.stateChanged.emit()
flush()
assert prop('ready') and bank.previews==peak
bank.touch()
flush()
assert_note('Cambió la mesa')
disabled()
assert bank.previews==peak and bank.writes==0
click('edPreview')
old=copy.deepcopy(bank.read[-1])
drag('edBody_R1',30,32)
assert prop('parts')[1]['v']>.23
disabled()
assert bank.previews==peak+1
click('edPreview')
assert bank.read[-1]==old
bank.used='superseded'
click('edApply')
assert_note('venció')
disabled()
assert not bank.stack
bank.occupied=True
click('edPreview')
assert_note('ocupada')
disabled()
bank.occupied=False
wire('CH1_a','CH1_b')
click('edPreview')
assert_note('Cortocircuito')
disabled()
pix('shorted')
wire('CH1_b','CH1_a')
wire('R1_a','R1_b')
click('edPreview')
assert_note('mismo nodo')
disabled()
click('edBack')
wire('R1_b','R2_a')
click('edPreview')
assert_note('Pin libre')
disabled()
click('edBack')
click('edBody_R2');click('edRemove')
assert len(prop('parts'))==2 and len(prop('wires'))==1
click('edBack')
assert len(prop('parts'))==3 and len(prop('wires'))==3
click('edBody_R1')
val('edValue','0')
assert_note('inválido')
assert prop('chosen')['value']==1000
val('edValue','1500')
assert prop('chosen')['value']==1500,prop('chosen')
click('edBody_CH1')
val('edValue','3,3')
val('edCurrent','80')
click('edPreview')
assert bank.read[-1]['source']==dict(volts=3.3,limitAmps=.08),bank.read[-1]
assert bank.read[-1]['elements'][0]['value']==1500
assert prop('ready')
click('edBody_CH1')
val('edValue','99')
assert_note('0–32')
val('edCurrent','7')
assert_note('10 a 3000')
assert prop('chosen')['value']==3.3 and prop('chosen')['limitAmps']==.08
pix('srcprops')
click('edNew')
click('edBack')
assert prop('supply')['value']==3.3 and prop('parts')[1]['value']==1500
click('edPreview')
click('edCancel');flush(200)
assert not bank.stack
reopen()
disabled()
reset()
for kind in ['R','C','CP']:
    circuit(kind)
    click('edPreview')
    pix('plan_'+kind)
    apply_undo(kind)
    reset()
circuit('CP',True)
click('edPreview')
assert_note('Polaridad')
disabled()
pix('polarity')
reset()
circuit('C')
click('edBody_C1')
val('edValue','220,5')
click('edPreview')
assert prop('ready') and abs(bank.read[-1]['elements'][1]['value']-220.5e-9)<1e-18
reset()
# Un retorno no debe ser obligatorio para usar una entrada válida.
circuit('C')
click('edBody_C1')
val('edValue','0',False)
prev=bank.previews
click('edPreview')
assert_note('inválido')
assert bank.previews==prev
disabled()
val('edValue','120',False)
click('edPreview')
assert prop('ready') and abs(bank.read[-1]['elements'][1]['value']-120e-9)<1e-18,bank.read[-1]
click('edBody_R1')
val('edValue','560',False)
click('edBody_C1')
click('edPreview')
assert bank.read[-1]['elements'][0]['value']==560 and bank.read[-1]['elements'][1]['value']==120e-9, bank.read[-1]
click('edBody_C1')
val('edValue','47',False)
wire('CH1_a','R1_a')
click('edBack')
click('edPreview')
assert bank.read[-1]['elements'][1]['value']==47e-9, bank.read[-1]
reset()
for width,height in [(640,480),(800,600),(1024,600),(1920,1080)]:
    w.resize(width,height)
    flush(100)
    print('viewport',width,height, 'grid',obj('edBoard').width(),obj('edBoard').height(),flush=True)
    circuit('C')
    click('edPreview')
    report('size')
    pix('rc_'+str(width))
    assert prop('ready')
    check_doc('C')
    reset()
startWrites,startPreview=bank.writes,bank.previews
w.resize(1280,720)
flush(100)

# Four body symbols, one pair of crossed wires, no source or test-injected graph.
for u,v,turn in [(.15,.5,False),(.85,.5,False),(.5,.19,True),(.5,.81,True)]:
    add('R',u,v)
    if turn: click('edTurn')
assert len(prop('parts'))==4
wire('R1_b','R2_a');wire('R3_b','R4_a')
a,b,c,d=[center('edPin_'+k) for k in ('R1_b','R2_a','R3_b','R4_a')]
assert (a.y()==b.y() and c.x()==d.x() and a.x()<c.x()<b.x() and c.y()<a.y()<d.y())
n=prop('nets')
assert n['R1.b']==n['R2.a'] and n['R3.b']==n['R4.a'] and n['R1.b']!=n['R4.a']
pix('crossing')
wire('R1_b','R4_a')
n=prop('nets')
assert n['R1.b']==n['R2.a']==n['R3.b']==n['R4.a']
wire('R4_a','R1_b')
assert prop('nets')['R3.b']!=prop('nets')['R1.b']
assert bank.writes==startWrites and bank.previews==startPreview
print("Crossing, intentional union and split; no calls to bridge or board.")
assert not messages,messages

reset()

# Tres piezas sin giro: la vuelta no puede tapar el positivo en el mismo
# carril. En una columna intermedia del lienzo deben verse ambos colores.
for kind,u in [('CH1',.14),('R',.50),('C',.86)]:
    add(kind,u,.50)
wire('CH1_a','R1_a');wire('R1_b','C1_a');wire('C1_b','CH1_b')
click('edPreview')
assert prop('ready')
check_doc('C')
pix('row')
a,b=center('edPin_CH1_b'),center('edPin_R1_a')
pad=obj('edBoard')
frame=w.grabWindow()
dpr=frame.devicePixelRatio()
x=round(dpr*(a.x()+b.x())/2)
y0=round(dpr*pad.mapToScene(QPointF(0,0)).y())
y1=round(y0+pad.height()*dpr)
colors=[frame.pixelColor(x,y).getRgb()[:3] for y in range(y0,y1)]
def has(rgb):
    return any(max(abs(u-v) for u,v in zip(px,rgb))<=10 for px in colors)
print("aligned traces: V+",has((247,137,104)),"0",has((101,133,253)))
assert has((247,137,104)) and has((101,133,253)), "superposición de las dos redes"


# Con CH1 y R girados 180°, los tres trazos atraviesan la misma
# abscisa en distintos carriles. El centro de R no puede ocultarlos.
for name in ('CH1','R1'):
    click('edBody_'+name)
    click('edTurn'); click('edTurn')
click('edPreview')
assert prop('ready')
check_doc('C')
pix('three_lanes')
x=round(dpr*center('edBody_R1').x())
frame=w.grabWindow()
colors=[frame.pixelColor(x,y).getRgb()[:3] for y in range(y0,y1)]
assert all(has(c) for c in ((247,137,104),(101,133,253),(55,164,145))), "tercer carril oculto"

for w0,h0 in [(640,480),(1024,600),(1280,720)]:
    w.resize(w0,h0)
    flush(50)
    assert prop('ready')
    for index in ['CH1_a','CH1_b','R1_a','R1_b','C1_a','C1_b']:
        p=center('edPin_'+index)
        assert 6<p.x()<w.width()-6 and 6<p.y()<w.height()-6
    pix('row_'+str(w0))
for symbol in ['C1','CH1','R1']:
    click('edBody_'+symbol)
    for turn in range(4):
        click('edTurn')
        assert not prop('ready')
        click('edPreview')
        assert prop('ready')
        check_doc('C')
        click('edBody_'+symbol)
assert not messages,messages
print('14 plans, 12 indexed turns and mirrored pair with preserved wire graph, 3 window sizes and 0 applications.',bank.previews-startPreview,bank.writes-startWrites)
# Al soltar un pin, la ayuda debe reflejar la red posterior al clic.
# Leer la etiqueta visible, no el dato que debería mostrarse.
def visible_pin_help(item):
    if not item.isVisible(): return
    text = item.property('text')
    if isinstance(text, str) and text.startswith('CH1.b · '): yield text
    for child in item.childItems(): yield from visible_pin_help(child)
def hover_pin(key):
    QTest.mouseMove(w, center('edPin_'+key), 1)
    flush(60)
def inspect_return(connected):
    flush(550)
    tips = list(visible_pin_help(w.contentItem()))
    linked = any(set(pair)=={'C1.b', 'CH1.b'} for pair in prop('wires'))
    assert linked == connected == (prop('nets')['C1.b']==prop('nets')['CH1.b'])
    assert tips == ['CH1.b · '+('0' if connected else 'sin conectar')], tips

reset()
w.resize(1280,720); flush(100)
p0, w0 = bank.previews, bank.writes
add('CH1', .13, .56); click('edTurn')
add('R', .50, .22)
add('C', .87, .56); click('edTurn')
wire('CH1_a','R1_a'); wire('R1_b','C1_a')
hover_pin('CH1_b'); inspect_return(False)
for linked in (True,False,True):
    for pin_name in ('C1_b','CH1_b'):
        hover_pin(pin_name); click('edPin_'+pin_name)
    inspect_return(linked)
assert (bank.previews,bank.writes)==(p0,w0)
pix('return_reconnected')
click('edPreview')
assert prop('ready')
check_doc('C')

# Otro retorno, R1 girada: la línea azul no debe aparentar un nudo en R1.a.
reset()
add('CH1', .12, .50)
add('R', .50, .50); click('edTurn')
add('C', .88, .50)
wire('CH1_a','R1_a'); wire('R1_b','C1_a'); wire('C1_b','CH1_b')
click('edPreview'); flush(80)
assert prop('ready') and bank.previews==p0+2 and bank.writes==w0
check_doc('C')
frame=w.grabWindow()
pin=center('edPin_R1_a')
scale=frame.devicePixelRatio()
def blue_at(x,y):
    pixel=frame.pixelColor(round(scale*x),round(scale*y)).getRgb()[:3]
    return max(abs(u-v) for u,v in zip(pixel,(101,133,253)))<=12
assert not any(blue_at(pin.x()+x,pin.y()+y) for x in range(-10,11)
               for y in range(-10,11) if x*x+y*y<121),'El retorno pisa la patilla de otra red'
assert any(sum(blue_at(pin.x()+x,pin.y()+y) for x in range(-48,-19))>=28
           for y in range(-50,30)),'El retorno desapareció'
pix('return_clearance')
print('Conectar, retirar y reconectar: textos visibles coherentes; línea independiente del pin R1.a.')

# Tres giros de CH1 y R1, primer cable al revés. El punto medio no
# puede atravesar la fuente si se acorta la salida del pin contiguo.
def place_at(kind, x, y, turns):
    board=obj('edBoard')
    add(kind,x/board.width(),y/board.height())
    for _ in range(turns): click('edTurn')
def assert_signal(frame, x1,y1,x2,y2,rgb,minimum):
    origin=obj('edBoard').mapToScene(QPointF(0,0))
    ox,oy=origin.x(),origin.y()
    scale=frame.devicePixelRatio()
    def hit(x,y):
        c=frame.pixelColor(round((ox+x)*scale),round((oy+y)*scale)).getRgb()[:3]
        return max(abs(a-b) for a,b in zip(c,rgb))<=20
    count=sum(hit(x,y) for x in range(x1,x2) for y in range(y1,y2))
    assert count>=minimum if minimum>0 else count==0, ((x1,y1,x2,y2),count,rgb)
    return count
reset()
place_at('CH1',208,16,3)
place_at('R',160,256,3)
place_at('C',336,16,0)
wire('R1_a','CH1_a'); wire('C1_a','R1_b'); wire('C1_b','CH1_b')
click('edPreview'); flush(80)
assert prop('ready') and bank.writes==w0
check_doc('C'); pix('near_source')
frame=w.grabWindow()
green=(55,164,145)
assert_signal(frame,174,39,191,45,green,0)
mid_count=assert_signal(frame,270,71,277,107,green,32)
# El retorno queda 12 px por encima del pin a de R1. Las redes deben
# continuar por carriles separados, no solaparse en ese último tramo.
reset()
place_at('CH1',416,176,1)
place_at('R',144,304,1)
place_at('C',208,128,2)
wire('C1_a','R1_b'); wire('CH1_b','C1_b'); wire('CH1_a','R1_a')
click('edPreview'); flush(80)
assert prop('ready') and bank.writes==w0
check_doc('C'); pix('near_lanes')
frame=w.grabWindow()
blue_count=assert_signal(frame,165,240,234,245,(101,133,253),62)
red_count=assert_signal(frame,165,247,234,252,(247,137,104),62)
print('Señales visibles: pin junto a CH1, retorno, positivo:',mid_count,blue_count,red_count)

report('complete')
assert not messages,messages
print('OK superado, interfaz aislada con puente simulado; no es EXE ni solver.')

