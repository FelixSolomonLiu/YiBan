"""Main window and the session-only transcript."""
import html
from PySide6.QtCore import Qt, QRectF, QPoint, QSize, QTimer, Signal
from PySide6.QtGui import QPainter, QColor, QPen, QLinearGradient, QCursor, QTextOption
from PySide6.QtWidgets import (QApplication, QWidget, QLabel, QPushButton, QToolButton, QFrame,
    QVBoxLayout, QHBoxLayout, QStackedWidget, QMenu, QPlainTextEdit, QTextBrowser, QDialog)
from art import font, icon, brand, Preview, BLUE, MUTED, INK
from overlay import flow, tool, DragWindow

PANEL_STYLE = """
 QWidget {color:#21283e;font:14px 'Microsoft YaHei UI';}
 QLabel {background:transparent;}
 QWidget#surface {background:transparent;}
 QFrame#card {background:white;border:1px solid #e3e6f0;border-radius:15px;}
 QFrame#divider {background:#eef0f6;max-height:1px;}
 QToolButton, QPushButton {border:none;border-radius:8px;background:transparent;}
 QToolButton:hover, QPushButton:hover {background-color:#e9ecf8;}
 QToolButton:pressed,QPushButton:pressed {background-color:#dfe0f2;}
 QToolButton#x:hover {background:#ffe1e5;}
 QPushButton#tab {color:#676e87;font-weight:500;font-size:15px;border-radius:10px;}
 QPushButton#tab:checked {background:white;color:#534bd8;font-weight:bold;border:1px solid #dfe0f0;}
 QFrame#bar {background:#eceef6;border-radius:13px;}
 QPushButton#choice {font-size:13px;padding:0 12px;border-radius:8px;background:#f4f5fa;color:#565f78;}
 QPushButton#choice:checked {background:#eae8ff;color:#5248d3;font-weight:bold;}
 QPushButton#link {font-size:13px;color:#5550ca;padding:6px 9px;}
 QPushButton#primary {color:white;font-size:17px;font-weight:bold;border-radius:13px;
   background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #6155ed,stop:1 #4e4bd1);}
 QPushButton#primary:hover {background:#4742c8;}
 QPushButton#primary:pressed {background:#3631b8;}
 QPushButton#primary:disabled {background:#9394bc;}
 QPushButton#menu {font-size:13px;color:#424965;background:#f4f5fa;text-align:right;padding:0 27px 0 9px;}
 QPlainTextEdit,QTextBrowser {background:#ffffff;padding:8px;border:1px solid #e0e4ef;
   border-radius:11px;selection-background-color:#625ada;font-size:16px;}
 QPlainTextEdit:focus {border:1px solid #8986f3;}
 QScrollBar:vertical {background:transparent;width:8px;margin:5px 0;}
 QScrollBar::handle:vertical {background:#c2c8de; min-height:25px;border-radius:4px;}
 QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical {height:0;}
 QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical {background:none;}
 QMenu {background:#fff;padding:6px;border:1px solid #e1e4f1;}
 QMenu::item {padding:8px 20px 8px 10px;border-radius:6px;}
 QMenu::item:selected {background:#eeedff;}
 QToolTip {background:#202745;color:white;padding:5px;border:none;}
"""


def label(text,px=14,color=INK,weight=400):
    w=QLabel(text)
    w.setTextFormat(Qt.PlainText)
    w.setStyleSheet(f"font:{weight} {px}px 'Microsoft YaHei UI';color:{color};background:transparent;")
    return w


def glyph(name,sz=18,color=MUTED):
    w=QLabel()
    w.setPixmap(icon(name,color).pixmap(sz,sz))
    w.setFixedSize(sz,sz)
    w.setAttribute(Qt.WA_TransparentForMouseEvents)
    return w


def btn(text,fn,style="choice",symbol=None,h=32):
    b=QPushButton(text)
    b.setCursor(Qt.PointingHandCursor)
    b.setObjectName(style)
    b.setFocusPolicy(Qt.NoFocus)
    b.setFixedHeight(h)
    if symbol:
        b.setIcon(icon(symbol, "#fff" if style=="primary" else BLUE))
        b.setIconSize(QSize(21,21) if style=="primary" else QSize(17,17))
    b.clicked.connect(fn)
    return b


def card(parent=None):
    x=QFrame(parent)
    x.setObjectName("card")
    return x


def row(name,ico):
    r=flow(QHBoxLayout,None,(0,0,0,0),8)
    r.addWidget(glyph(ico,18,"#757d98"))
    r.addWidget(label(name,14,"#353d59",500))
    r.addStretch()
    return r


def rule(parent):
    d=QFrame()
    d.setObjectName("divider")
    d.setFixedHeight(1)
    parent.addWidget(d)


class Pick(QPushButton):
    picked=Signal(str)
    def __init__(self,items,initial,width=190):
        super().__init__()
        self.setCursor(Qt.PointingHandCursor)
        self.setObjectName("menu")
        self.setFixedSize(width,32)
        self.setFocusPolicy(Qt.NoFocus)
        self.arrow=glyph("down",15)
        self.arrow.setParent(self)
        self.arrow.move(width-23,8)
        self.items=items
        self.value=initial
        self.select(initial,False)
        self.clicked.connect(self.popup)
    def select(self,v,notify=True):
        self.value=v
        title=self.items.get(v,v.replace(" [Loopback]",""))
        self.setText(self.fontMetrics().elidedText(title,Qt.ElideRight,self.width()-42))
        self.setToolTip(title)
        if notify:
            self.picked.emit(v)
    def popup(self):
        menu=QMenu(self)
        for k,t in self.items.items():
            a=menu.addAction(t)
            if k==self.value:
                a.setIcon(icon("check",BLUE))
            a.triggered.connect(lambda _,q=k:self.select(q))
        menu.exec(self.mapToGlobal(QPoint(0,self.height()+3)))
        menu.deleteLater()


class Transcript(QDialog):
    clear=Signal()
    def __init__(self,parent,records,guide=False):
        super().__init__(parent)
        self.setWindowTitle("译伴 · 使用帮助" if guide else "译伴 · 本次记录")
        self.setWindowFlag(Qt.WindowContextHelpButtonHint,False)
        self.resize(518,510)
        self.setStyleSheet(PANEL_STYLE+"QDialog{background:#f7f8fc;}")
        col=flow(QVBoxLayout,self,(20,17,20,20),12)
        self.viewer=QTextBrowser()
        self.viewer.setOpenExternalLinks(False)
        self.viewer.setOpenLinks(False)
        self.viewer.setWordWrapMode(QTextOption.WrapAtWordBoundaryOrAnywhere)
        if guide:
            col.addWidget(label("快速上手",19,INK,700))
            self.viewer.setHtml("""
            <h4 style="color:#534bd8;">视频声音　Ctrl + F8</h4>
            <p>先播放英文视频，再开始翻译。程序读取选定播放设备上的混合声音，包括其他应用。使用耳机时请选择相同的输出设备。</p>
            <p>字幕会随语音修正。拖动字幕可以移动，鼠标移入显示工具栏。没有画面时，先试试窗口化或无边框播放。</p>
            <h4 style="color:#534bd8;">网页框选　Ctrl + F9</h4>
            <p>拖动框选一栏英文正文或视频里的英文字幕，松开后自动识别。向下滚动，译文会跟着更新。可以拖动浮窗顶栏，拖右下角改变大小。再按一次快捷键即可重选。按 Esc 取消框选。</p>
            <h4 style="color:#534bd8;">快捷操作</h4>
            <p>Ctrl + F10　暂停或继续<br>Ctrl + F11　停止并返回主界面</p>
            <p>受保护画面或声音可能无法读取。短句、背景音、专有名词和密集排版会影响结果。一次只运行一种实时模式。</p>
            <p>识别与翻译均在本机完成。程序不使用麦克风，不保存录音或截图。仅在本次运行中保留最近的翻译记录，关闭程序后自动清空。</p>
            """)
            col.addWidget(self.viewer)
        else:
            self.records=records
            col.addWidget(label("本次记录",19,INK,700))
            col.addWidget(label("仅保留在内存中，退出后自动清空。",13,MUTED))
            col.addWidget(self.viewer,1)
            bottom=flow(QHBoxLayout)
            bottom.addWidget(btn(" 清空",self.erase,"link","trash"))
            bottom.addStretch()
            self.copy=btn(" 复制全部",self.copy_all,"link","copy")
            bottom.addWidget(self.copy)
            col.addLayout(bottom)
            self.refresh()
    def refresh(self):
        parts=[]
        for stamp,source,en,zh in reversed(self.records):
            src=html.escape(en).replace("\n","<br>")
            dst=html.escape(zh).replace("\n","<br>")
            parts.append(f'<p style="color:#645ad6;font-size:12px;margin:6px 0;">{stamp}　{source}</p>'
                         f'<p style="font-size:16px;margin-bottom:4px;">{dst}</p>'
                         f'<p style="font-size:14px;color:#737d94;margin:2px 0 20px;">{src}</p>')
        self.viewer.setHtml("".join(parts) or '<p style="color:#717994;">还没有翻译记录。</p>')
    def copy_all(self):
        if self.records:
            QApplication.clipboard().setText("\n\n".join(f"{t}　{s}\n{zh}\n{en}" for t,s,en,zh in self.records))
            self.copy.setText(" 已复制")
    def erase(self):
        self.records.clear()
        self.refresh()
        self.clear.emit()


class Panel(DragWindow):
    def build(self):
        self.setWindowTitle("译伴 · 实时翻译")
        self.setWindowFlags(Qt.Window | Qt.FramelessWindowHint | Qt.WindowMinimizeButtonHint)
        self.setAttribute(Qt.WA_TranslucentBackground)
        self.setObjectName("surface")
        self.setStyleSheet(PANEL_STYLE)
        self.setFixedSize(608,644)
        outer=flow(QVBoxLayout,self,(25,15,25,15),0)
        top=flow(QHBoxLayout,None,(0,0,0,0),7)
        logo=QLabel()
        logo.setPixmap(brand(40))
        top.addWidget(logo)
        top.addWidget(label("译伴",23,INK,700))
        top.addSpacing(2)
        top.addWidget(label("实时翻译",14,MUTED))
        top.addStretch()
        top.addWidget(tool("history","本次翻译记录",self.history,False,sz=19))
        top.addWidget(tool("help","使用帮助与快捷键",self.help,False,sz=19))
        top.addWidget(label("│",13,"#d6d9e8"))
        top.addWidget(tool("min","最小化",self.showMinimized))
        close=tool("close","退出译伴",self.close)
        close.setObjectName("x")
        top.addWidget(close)
        outer.addLayout(top)
        outer.addSpacing(18)
        nav=QFrame()
        nav.setObjectName("bar")
        nav.setFixedHeight(51)
        lay=flow(QHBoxLayout,nav,(4,4,4,4),2)
        self.tabs=[]
        for i,(name,symbol) in enumerate([("视频声音","video"),("网页框选","area"),("文本翻译","text")]):
            b=btn("  "+name,lambda _,idx=i:self.goto(idx),"tab",symbol,43)
            b.setCheckable(True)
            b.setIconSize(QSize(20,20))
            b.symbol=symbol
            lay.addWidget(b,1)
            self.tabs.append(b)
        outer.addWidget(nav)
        lang=flow(QHBoxLayout,None,(3,0,3,0),11)
        lang.addWidget(label("英语",15,INK,600))
        lang.addWidget(glyph("arrow",19,"#8b90ad"))
        lang.addWidget(label("简体中文",15,INK,600))
        lang.addStretch()
        lang.addWidget(glyph("shield",16,"#228575"))
        lang.addWidget(label("本地离线",13,"#197969",500))
        outer.addLayout(lang)
        lang.setContentsMargins(3,15,3,15)
        self.stack=QStackedWidget()
        self.stack.setFixedHeight(354)
        self.stack.addWidget(self.video_page())
        self.stack.addWidget(self.web_page())
        self.stack.addWidget(self.text_page())
        outer.addWidget(self.stack)
        outer.addStretch()
        self.action=btn("",self.trigger,"primary","play",53)
        self.hint=label("",12,"#988eed")
        self.hint.setParent(self.action)
        self.hint.setStyleSheet("color:#e9e8ff;font:13px 'Segoe UI';background:rgba(255,255,255,28);border-radius:6px;")
        self.hint.setAlignment(Qt.AlignCenter)
        self.hint.setGeometry(461,13,82,27)
        self.hint.setAttribute(Qt.WA_TransparentForMouseEvents)
        outer.addWidget(self.action)
        outer.addSpacing(10)
        self.foot=label("",13,MUTED)
        self.foot.setAlignment(Qt.AlignCenter)
        self.foot.setMinimumHeight(21)
        outer.addWidget(self.foot)

    def choices(self,index):
        pair=[]
        for flag,title in [(True,"双语"),(False,"仅中文")]:
            b=btn(title,lambda _,k=index,v=flag:self.configure(k,"both",v))
            b.setCheckable(True)
            pair.append(b)
        self.both_buttons.append(pair)
        return pair

    def sizes(self,index):
        line=flow(QHBoxLayout,None,space=4)
        line.addWidget(tool("minus","缩小文字",lambda:self.step_size(index,-2),w=29))
        num=label("26",14,INK,600)
        num.setFixedWidth(28)
        num.setAlignment(Qt.AlignCenter)
        self.numbers.append(num)
        line.addWidget(num)
        line.addWidget(tool("plus","放大文字",lambda:self.step_size(index,2),w=29))
        return line

    def video_page(self):
        page=QWidget()
        col=flow(QVBoxLayout,page)
        self.preview=Preview()
        col.addWidget(self.preview)
        col.addSpacing(13)
        box=card()
        lines=flow(QVBoxLayout,box,(18,4,14,4),0)
        src=row("声音来源","sound")
        self.device=Pick({"":"系统默认播放设备"},self.prefs["device"],294)
        self.device.picked.connect(lambda val:self.configure(0,"device",val))
        src.addWidget(self.device)
        lines.addLayout(src,1)
        rule(lines)
        speed=row("语音识别","speed")
        self.quality=Pick({"fast":"快速响应","best":"精细识别"},self.prefs["quality"],125)
        self.quality.picked.connect(lambda val:self.configure(0,"quality",val))
        speed.addWidget(label("精细模式会增加字幕延迟",12,"#818aa1"))
        speed.addSpacing(2)
        speed.addWidget(self.quality)
        lines.addLayout(speed,1)
        rule(lines)
        style=row("字幕样式","cc")
        for b in self.choices(0):
            style.addWidget(b)
        style.addSpacing(5)
        style.addWidget(tool("opacity","切换字幕底色深浅",self.cycle_alpha))
        style.addWidget(label("│",13,"#d3d8e8"))
        style.addLayout(self.sizes(0))
        lines.addLayout(style,1)
        col.addWidget(box,1)
        return page

    def web_page(self):
        page=QWidget()
        col=flow(QVBoxLayout,page)
        demo=card()
        a=flow(QVBoxLayout,demo,(21,16,21,16),8)
        a.addWidget(label("框选网页上的英文段落",17,INK,700))
        a.addWidget(label("阅读浮窗会显示译文。滚动网页，选区里的新内容会自动翻译。",13,MUTED))
        a.addSpacing(3)
        diagram=flow(QHBoxLayout,None,space=12)
        sample=label("The city wakes up\nat sunrise.",15)
        sample.setStyleSheet("background:#f7f7ff;border:2px dashed #a29ef1;border-radius:10px;color:#42496a;font:16px 'Segoe UI';padding:14px;")
        diagram.addWidget(sample,1)
        diagram.addWidget(glyph("arrow",22,BLUE))
        self.read_demo=QLabel()
        self.read_demo.setWordWrap(True)
        self.read_demo.setStyleSheet("background:#1a203a;border-radius:10px;padding:8px;color:white;")
        diagram.addWidget(self.read_demo,1)
        a.addLayout(diagram,1)
        demo.setFixedHeight(183)
        col.addWidget(demo)
        col.addSpacing(13)
        box=card()
        lines=flow(QVBoxLayout,box,(18,4,14,4),0)
        speed=row("检查间隔","history")
        self.frequency=Pick({"350":"0.35 秒","650":"0.65 秒","1200":"1.2 秒","2000":"2 秒"},self.prefs["period"],124)
        self.frequency.picked.connect(lambda val:self.configure(1,"period",val))
        speed.addWidget(label("画面不变时跳过识别",12,"#818aa1"))
        speed.addWidget(self.frequency)
        lines.addLayout(speed,1)
        rule(lines)
        style=row("浮窗内容","layers")
        for b in self.choices(1):
            style.addWidget(b)
        lines.addLayout(style,1)
        rule(lines)
        size=row("译文字号","text")
        size.addLayout(self.sizes(1))
        lines.addLayout(size,1)
        col.addWidget(box,1)
        return page

    def text_page(self):
        page=QWidget()
        col=flow(QVBoxLayout,page,space=5)
        bar=flow(QHBoxLayout)
        bar.addWidget(label("英文原文",14,INK,600))
        bar.addStretch()
        bar.addWidget(btn(" 清空",self.reset_input,"link","trash"))
        bar.addWidget(btn(" 粘贴",self.paste_input,"link","paste"))
        col.addLayout(bar)
        self.edit=QPlainTextEdit()
        self.edit.setStyleSheet("QPlainTextEdit {background:#fff;border:1px solid #d7ddef;border-radius:12px;padding:9px;font-size:16px;} QPlainTextEdit:focus{border:1px solid #948cf3;}")
        self.edit.setPlaceholderText("输入或粘贴英文，稍作停顿即可看到译文…")
        self.edit.textChanged.connect(self.edited)
        col.addWidget(self.edit,1)
        bar=flow(QHBoxLayout)
        bar.addWidget(label("中文译文",14,INK,600))
        bar.addStretch()
        self.copy_btn=btn(" 复制译文",self.copy_text,"link","copy")
        bar.addWidget(self.copy_btn)
        col.addLayout(bar)
        self.result=QTextBrowser()
        self.result.setStyleSheet("QTextBrowser {background:#fff;border:1px solid #d7ddef;border-radius:12px;padding:9px;font-size:16px;}")
        self.result.setOpenExternalLinks(False)
        self.result.setPlaceholderText("译文会显示在这里")
        col.addWidget(self.result,1)
        return page

    def paintEvent(self,e):
        p=QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        g=QLinearGradient(0,0,self.width(),self.height())
        g.setColorAt(0,QColor("#f1f1fe"))
        g.setColorAt(.39,QColor("#f9faff"))
        g.setColorAt(1,QColor("#f5f7fe"))
        p.setBrush(g)
        p.setPen(QPen(QColor("#c8cce1"),1))
        p.drawRoundedRect(QRectF(self.rect()).adjusted(.5,.5,-.5,-.5),21,21)
        p.end()
